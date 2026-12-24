"""Espressif's wpa_supplicant on our cryptography joins access points.

The access point's side is test_wifi.py's and wifi_wpa3.py's: Python written
from the standard, with nothing of the supplicant or of our C code in it.
Between them stands vendor_wpa_library.c, a model of the closed library.
Nothing here opens a network or a device.
"""
import collections
import functools
import random
import struct
import subprocess
import unittest

import test_wifi as t
import wifi_wpa3 as w
from test_wifi_wpa3 import protect, reveal, igtk_kde, mic, EVERYONE, RSNX

w.element_direct = functools.lru_cache(None)(w.element_direct)
w.element_hunted = functools.lru_cache(None)(w.element_hunted)

Link = collections.namedtuple("Link", "state why reason wpa3 joined ended only reached channel rssi low high sae")
Facts = collections.namedtuple("Facts", "used peak blocks refused weak stuck wpa3_only fails_left")
APART, JOINING, JOINED, LEAVING = range(4)
FINE, ABSENT, PASSWORD, SECURITY, GONE, SENT_AWAY, LEFT, NO_LUCK = range(8)
CONNECTED, DISCONNECTED = 4, 5
OPEN, WPA2_LEAST, WPA3_LEAST = range(3)
CCMP, IGTK = 3, 7                      # the library's numbers for key kinds
PSK, PSK_SHA256, SAE = 2, 6, 8
AUTH, ASSOC, DEAUTH, DISASSOC = 0xB0, 0x00, 0xC0, 0xA0
CAPABLE, REQUIRED = 0x80, 0xC0         # of protecting management frames
OTHER = bytes.fromhex("021122334466")


class Bridge(t.Bridge):
    def __init__(self, seed=1):
        self.proc = subprocess.Popen([str(t.BRIDGE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.channel = 0
        self.seed = seed
        self.start()

    def start(self):
        assert self.call("I", t.STA + struct.pack("<I", self.seed)) == [("B", b"\1")]

    def stop(self):
        return Facts(*struct.unpack("<8I", self.call("O")[-1][1]))

    def facts(self):
        return Facts(*struct.unpack("<8I", self.call("M")[0][1]))

    def receive(self, frame, rssi=-40):
        return self.call("R", bytes([rssi & 0xFF]) + frame)

    def link(self):
        return Link(*self.call("Q")[0][1])

    def connect(self, name, password, least=WPA2_LEAST):
        return self.call("C", bytes([least, len(name)]) + name + password.encode())

    def spoil(self, unheard=False, stuck=False, fails=0, careless=False):
        self.call("X", bytes([unheard, stuck]) + struct.pack("<IB", fails, careless))


def keys(out):
    """Pairwise or not, kind, number, sequence and key of each installation."""
    return [(d[0], d[1], d[2], int.from_bytes(d[3:9], "little"), d[9:]) for k, d in out if k == "K"]


def events(out):
    return [tuple(d) for k, d in out if k == "V"]


def rsn(akms, capabilities, group=4, pairwise=(4,)):
    body = b"\1\0\0\x0f\xac" + bytes([group, len(pairwise), 0])
    body += b"".join(bytes([0, 0x0F, 0xAC, p]) for p in pairwise) + bytes([len(akms), 0])
    body += b"".join(bytes([0, 0x0F, 0xAC, a]) for a in akms) + bytes([capabilities, 0])
    return bytes([48, len(body)]) + body


class Point(t.AccessPoint):
    """One access point. It does what the strictest one may."""

    def __init__(self, bridge, akms=(PSK,), capabilities=0, h2e=False, password=t.PASS, bssid=t.AP, element=None):
        super().__init__(bridge, password if len(password) < 64 else "x" * 8)
        if len(password) == 64:
            self.pmk = bytes.fromhex(password)
        self.password, self.h2e, self.bssid = password, h2e, bssid
        self.pmf = bool(capabilities)
        self.akm = SAE if SAE in akms else PSK_SHA256 if PSK_SHA256 in akms else PSK
        self.element = element or rsn(akms, capabilities)
        self.rsnx = RSNX if h2e else b""
        self.igtk, self.igtk_id, self.ipn = bytes(range(0xC0, 0xD0)), 4, 0
        self.mgmt_pn = 0
        self.known = {}                 # PMKs of stations that were here
        self.version = {PSK: 2, PSK_SHA256: 3, SAE: 0}[self.akm]

    # Frames.
    def beacon(self):
        return t.beacon(self.element + self.rsnx, bssid=self.bssid)

    def mgmt(self, kind, body, da=t.STA):
        return t.mgmt(kind, body, da=da, sa=self.bssid, bssid=self.bssid)

    def give(self, frame):
        return self.bridge.receive(frame)

    def scan(self, rssi=-40):
        """The first frame that the station sends us."""
        self.bridge.receive(self.beacon(), rssi=rssi)
        out = self.bridge.tick(1500)
        sent = t.frames(out)
        assert len(sent) == 1, out
        return self.ours(sent[0], AUTH)

    def ours(self, frame, kind):
        assert frame[0] == kind and frame[4:10] == frame[16:22] == self.bssid and frame[10:16] == t.STA
        return frame[24:]

    # From authentication to association.
    @property
    def status(self):
        return w.STATUS_H2E if self.h2e else 0

    def auth(self, transaction, status, body=b"", alg=3):
        return self.mgmt(AUTH, struct.pack("<HHH", alg, transaction, status) + body)

    def commit_of(self, body, token=b""):
        assert body[:8] == struct.pack("<HHHH", 3, 1, self.status, 19), body.hex()
        body = body[8:]
        if self.h2e:
            assert body[96:] == (bytes([255, len(token) + 1, 93]) + token if token else b"")
            return body[:96]
        assert body[:len(token)] == token and len(body) == len(token) + 96
        return body[len(token):]

    def answer(self, body, token=b""):
        """Our commit. Returns the station's confirm."""
        self.sae = w.Sae(self.password, t.SSID, self.bssid, t.STA, self.h2e)
        self.sae.process(self.commit_of(body, token))
        out = t.frames(self.give(self.auth(1, self.status, b"\x13\0" + self.sae.commit)))
        assert len(out) == 1
        body = self.ours(out[0], AUTH)
        assert body[:6] == struct.pack("<HHH", 3, 2, 0) and len(body) == 40
        return body[6:]

    def authenticate(self, body=None):
        """Returns the association request."""
        body = self.scan() if body is None else body
        if body[:2] == b"\3\0":
            assert self.akm == SAE
            assert self.sae_confirmed(self.answer(body)), "the passwords differ"
            out = self.give(self.auth(2, 0, self.sae.confirm()))
            self.pmk = self.known[self.sae.pmkid] = self.sae.pmk
        else:
            assert body == b"\0\0\1\0\0\0"
            out = self.give(self.auth(2, 0, alg=0))
        sent = t.frames(out)
        assert len(sent) == 1 and len(out) == 1, out
        return self.ours(sent[0], ASSOC)

    def sae_confirmed(self, confirm):
        return self.sae.genuine(confirm)

    def accept(self, body):
        """Checks what the station wants."""
        found = t.elements(body[4:])
        assert found[0] == t.SSID
        self.sta_rsn = bytes([48, len(found[48])]) + found[48]
        self.pmkid = b""
        want = rsn([self.akm], found[48][18] if self.pmf else 0)
        if self.pmf:
            assert found[48][18] & 0x80
            count, self.pmkid = found[48][20], found[48][22:-4]
            assert len(self.pmkid) == 16 * count
            want = bytes([48, len(want) + 4 + len(self.pmkid)]) + want[2:] + bytes([count, 0]) + self.pmkid
            want += b"\0\x0f\xac\6"
        assert self.sta_rsn == want, self.sta_rsn.hex()
        # With SAE it says that it knows the hash, whatever we know.
        rsnx = RSNX if self.akm == SAE else b""
        assert found.get(244, b"") == rsnx[2:]
        self.sta_rsn += rsnx
        if self.pmkid:
            self.pmk = self.known[self.pmkid]
        out = self.give(self.mgmt(0x10, struct.pack("<HHH", 0x11, 0, 0xC001)))
        assert out == [], out

    def associate(self):
        self.accept(self.authenticate())

    # Keys.
    def mic(self, kck, frame):
        if self.akm != PSK:
            return mic(kck, frame)
        return t.hmac.new(kck, frame[:81] + bytes(16) + frame[97:], t.hashlib.sha1).digest()[:16]

    def key(self, info, data=b"", nonce=bytes(32), kck=None, replay=None):
        if replay is None:
            self.replay += 1
            replay = self.replay
        frame = t.eapol_key(info | self.version, replay, nonce, data, rsc=(5).to_bytes(8, "little"))
        if kck:
            frame = frame[:81] + self.mic(kck, frame) + frame[97:]
        return frame

    def data_frame(self, payload, encrypted=None, da=t.STA, group_key=False, sa=None):
        sa = sa or (self.bssid if payload[:2] == b"\x88\x8e" else t.PEER)
        header = b"\x08\2\0\0" + da + self.bssid + sa + b"\x20\1"
        body = t.SNAP + payload
        if encrypted is None:
            return header + body
        if group_key:
            self.group_pn += 1
            return t.ccmp_encrypt(encrypted, header, body, self.group_pn, self.gtk_id)
        self.pn += 1
        return t.ccmp_encrypt(encrypted, header, body, self.pn)

    def sent_eapol(self, out, encrypted=False):
        result = []
        for f in t.frames(out):
            assert f[0] == 8 and f[1] == (0x41 if encrypted else 1)
            assert f[4:10] == f[16:22] == self.bssid and f[10:16] == t.STA
            body = f[24:]
            if encrypted:
                pn, number, body = t.ccmp_decrypt(self.tk, f)
                assert body and number == 0
                assert pn > self.heard_pn, "a packet number twice under one key"
                self.heard_pn = pn
            assert body[:8] == t.SNAP + b"\x88\x8e"
            result.append(t.parse_key(body[8:]))
        return result

    def message1(self, encrypted=False, **k):
        out = self.give(self.eapol(self.key(t.PAIRWISE | t.ACK, nonce=self.anonce, **k), encrypted))
        return self.sent_eapol(out, encrypted)

    def derive(self, snonce):
        if self.akm == PSK:
            return t.ptk(self.pmk, self.bssid, t.STA, self.anonce, snonce)
        data = min(self.bssid, t.STA) + max(self.bssid, t.STA)
        data += min(self.anonce, snonce) + max(self.anonce, snonce)
        return w.kdf(self.pmk, b"Pairwise key expansion", data, 48)

    def message2(self, encrypted=False):
        """Whether the station has the same key."""
        m2 = self.message1(encrypted)
        assert len(m2) == 1 and m2[0]["info"] == self.version | t.PAIRWISE | t.MIC
        assert m2[0]["data"] == self.sta_rsn and m2[0]["replay"] == self.replay
        self.ptk = self.derive(m2[0]["nonce"])
        return self.mic(self.ptk[:16], m2[0]["raw"]) == m2[0]["mic"]

    def key_data(self):
        return (self.element + self.rsnx + t.gtk_kde(self.gtk_id, self.gtk)
                + (igtk_kde(self.igtk_id, self.ipn, self.igtk) if self.pmf else b""))

    def third(self, data=None, **k):
        """Message 3 as a key frame."""
        data = t.key_wrap(self.ptk[16:32], t.pad_key_data(self.key_data() if data is None else data))
        k.setdefault("kck", self.ptk[:16])
        return self.key(t.PAIRWISE | t.INSTALL | t.ACK | t.MIC | t.SECURE | t.ENCRYPTED, data, self.anonce, **k)

    def fourth(self, out, encrypted=False):
        m4 = self.sent_eapol(out, encrypted)
        assert len(m4) == 1 and m4[0]["info"] == self.version | t.PAIRWISE | t.MIC | t.SECURE
        assert self.mic(self.ptk[:16], m4[0]["raw"]) == m4[0]["mic"]
        assert m4[0]["replay"] == self.replay and m4[0]["data"] == b""

    def installed(self):
        """What a station that finished has in its hardware."""
        want = [(1, CCMP, 0, 0, self.ptk[32:48]), (0, CCMP, self.gtk_id, 5, self.gtk)]
        if self.pmf:
            want.insert(0, (0, IGTK, self.igtk_id, 0, self.igtk))
        return want

    def handshake(self):
        assert self.message2(), "the passwords differ"
        out = self.give(self.eapol(self.third()))
        self.fourth(out)
        self.tk = self.ptk[32:48]
        self.pn = self.heard_pn = self.mgmt_pn = 0
        self.group_pn = 5
        return out

    def renew_group(self, data=None, kck=None, wrapped=None, replay=None):
        """The group key handshake. Returns what happened, and whether the station answered."""
        data = t.gtk_kde(self.gtk_id, self.gtk) + (
            igtk_kde(self.igtk_id, self.ipn, self.igtk) if self.pmf else b"") if data is None else data
        frame = self.key(t.ACK | t.MIC | t.SECURE | t.ENCRYPTED,
                         wrapped or t.key_wrap(self.ptk[16:32], t.pad_key_data(data)),
                         kck=kck or self.ptk[:16], replay=replay)
        out = self.give(self.eapol(frame, encrypted=True))
        answers = [] if events(out) else self.sent_eapol(out, encrypted=True)
        for m in answers:
            assert m["info"] == self.version | t.MIC | t.SECURE
            assert self.mic(self.ptk[:16], m["raw"]) == m["mic"] and m["replay"] == self.replay
        return out, len(answers)


KINDS = {
    "WPA2": dict(),
    "WPA2, protected frames": dict(capabilities=CAPABLE),
    "WPA2, SHA-256": dict(akms=(PSK_SHA256,)),
    "WPA2, SHA-256, protected frames only": dict(akms=(PSK_SHA256,), capabilities=REQUIRED),
    "WPA2, either hash": dict(akms=(PSK, PSK_SHA256), capabilities=CAPABLE),
    "WPA3, loop": dict(akms=(SAE,), capabilities=REQUIRED),
    "WPA3, hash to element": dict(akms=(SAE,), capabilities=REQUIRED, h2e=True),
    "both, loop": dict(akms=(PSK, SAE), capabilities=CAPABLE),
    "both, hash to element": dict(akms=(PSK, SAE), capabilities=CAPABLE, h2e=True),
}
WPA2, WPA2_PMF = KINDS["WPA2"], KINDS["WPA2, protected frames"]
LOOP, HASH = KINDS["WPA3, loop"], KINDS["WPA3, hash to element"]


class Joining(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()

    def tearDown(self):
        """Whatever happened, the supplicant gives all memory back."""
        self.bridge.spoil()
        self.stop()
        self.bridge.close()

    def stop(self):
        facts = self.bridge.stop()
        self.assertEqual((facts.used, facts.blocks), (0, 0))
        self.assertEqual(facts.refused, 0)

    def fresh(self):
        """Nothing left from the last join: no cached key, no state."""
        self.stop()
        self.bridge.start()

    def point(self, typed=None, **k):
        ap = Point(self.bridge, **k)
        self.assertEqual(self.bridge.connect(t.SSID, typed or ap.password), [("B", b"\1")])
        return ap

    def online(self, **k):
        ap = self.point(**k)
        ap.associate()
        out = ap.handshake()
        self.assertEqual(events(out), [(CONNECTED, 0)])
        return ap

    def leave(self):
        self.assertEqual(self.bridge.call("D")[-1], ("B", b"\1"))
        link = self.bridge.link()
        self.assertEqual((link.state, link.why), (APART, LEFT))

    def assertApart(self, why, reason, out=None):
        link = self.bridge.link()
        self.assertEqual((link.state, link.why, link.reason), (APART, why, reason))
        if out is not None:
            self.assertEqual(events(out), [(DISCONNECTED, reason)])

    def exchange(self, ap):
        """A packet each way, and one to everybody."""
        ip = bytes(range(28))
        out = ap.give(ap.data_frame(b"\x08\0" + ip, ap.tk))
        self.assertEqual(out, [("P", t.ether(t.STA, t.PEER, 0x0800, ip))])
        out = ap.give(ap.data_frame(b"\x08\6" + ip, ap.gtk, da=EVERYONE, group_key=True))
        self.assertEqual(out, [("P", t.ether(EVERYONE, t.PEER, 0x0806, ip))])
        out = self.bridge.call("E", t.ether(t.PEER, t.STA, 0x0800, ip))
        pn, _, body = t.ccmp_decrypt(ap.tk, t.frames(out)[0])
        self.assertEqual(body, t.SNAP + b"\x08\0" + ip)
        self.assertGreater(pn, ap.heard_pn)
        ap.heard_pn = pn


class Kinds(Joining):
    def test_every_kind(self):
        for name, kind in KINDS.items():
            with self.subTest(name):
                self.fresh()
                ap = self.point(**kind)
                self.assertEqual(self.bridge.link().state, JOINING)
                ap.associate()
                out = ap.handshake()
                self.assertEqual(sorted(keys(out)), sorted(ap.installed()))
                self.assertEqual(events(out), [(CONNECTED, 0)])
                link = self.bridge.link()
                self.assertEqual((link.state, link.why, link.reason), (JOINED, FINE, 0))
                self.assertEqual(link.wpa3, ap.akm == SAE)
                self.exchange(ap)
                self.leave()

    def test_key_as_digits(self):
        key = "0123456789abcdefABCDEF" + "5a" * 21
        ap = self.online(password=key)
        self.exchange(ap)

    def test_what_is_no_password(self):
        for password in ("", "seven77", "x" * 65, "g" * 64, "tab\tinside", "\u00e9" * 8):
            self.assertEqual(self.bridge.connect(t.SSID, password), [("B", b"\0")])
        for name in (b"", b"x" * 33, b"a\0b"):
            self.assertEqual(self.bridge.connect(name, t.PASS), [("B", b"\0")])
        for password, least in ((t.PASS, OPEN), ("", WPA2_LEAST), ("", WPA3_LEAST), (t.PASS, 3)):
            self.assertEqual(self.bridge.connect(t.SSID, password, least), [("B", b"\0")])
        self.assertEqual(self.bridge.link().state, APART)

    def test_one_at_a_time(self):
        no = [("B", b"\0")]
        self.assertEqual(self.bridge.call("D"), no)
        ap = self.point()
        self.assertEqual(self.bridge.connect(t.SSID, t.PASS), no)
        ap.associate()
        ap.handshake()
        self.assertEqual(self.bridge.connect(t.SSID, t.PASS), no)
        self.assertEqual(self.bridge.call("J"), no)
        self.assertEqual(self.bridge.link().state, JOINED)
        self.exchange(ap)

    def test_strongest_is_taken(self):
        self.bridge.connect(t.SSID, t.PASS)
        near, far = Point(self.bridge, bssid=OTHER), Point(self.bridge)
        self.bridge.receive(far.beacon(), rssi=-70)
        near.associate()
        near.handshake()
        self.assertEqual(self.bridge.link().state, JOINED)


class Refusals(Joining):
    def refused(self, element, why, reason, weak=0):
        ap = self.point(element=element)
        self.bridge.receive(ap.beacon())
        before = self.bridge.facts().weak
        out = self.bridge.tick(1500)
        self.assertEqual(t.frames(out), [])
        self.assertApart(why, reason, out)
        self.assertEqual(self.bridge.facts().weak - before, weak)

    def test_nothing_there(self):
        self.bridge.connect(t.SSID, t.PASS)
        self.assertApart(ABSENT, 201, self.bridge.tick(1500))

    def test_without_wpa2(self):
        for element in (b"\x30\0", rsn([1], 0), rsn([PSK], REQUIRED)[:14]):
            self.refused(element, SECURITY, 210)

    def test_tkip(self):
        """As the group key's cipher, or as the only one."""
        self.refused(rsn([PSK], 0, group=2, pairwise=(2, 4)), SECURITY, 205, weak=1)
        self.refused(rsn([PSK], 0, group=2, pairwise=(2,)), SECURITY, 205, weak=1)

    def test_ccmp_is_taken_where_both_are_offered(self):
        ap = self.online(element=rsn([PSK], 0, pairwise=(2, 4)))
        self.exchange(ap)

    def test_next_one_after_a_refusal(self):
        self.bridge.connect(t.SSID, t.PASS)
        near = Point(self.bridge, bssid=OTHER, element=rsn([PSK], 0, group=2, pairwise=(2, 4)))
        self.bridge.receive(near.beacon(), rssi=-20)
        far = Point(self.bridge)
        far.associate()
        far.handshake()
        self.assertEqual(self.bridge.link().state, JOINED)


class Least(Joining):
    """What an access point must have at least. The library compares, and so do we."""

    def offered(self, password, least, beacon, careless):
        self.bridge.spoil(careless=careless)
        self.assertEqual(self.bridge.connect(t.SSID, password, least), [("B", b"\1")])
        self.bridge.receive(beacon)
        return self.bridge.tick(1500)

    def refused(self, password, least, beacon):
        for careless in (False, True):
            before = self.bridge.facts().weak
            out = self.offered(password, least, beacon, careless)
            self.assertEqual(t.frames(out), [])
            self.assertApart(SECURITY, 205 if careless else 210, out)
            self.assertEqual(self.bridge.facts().weak - before, careless)

    def test_an_open_one_only_where_it_is_asked_for(self):
        open_one = t.beacon(b"", bssid=t.AP, privacy=False)
        for least in (WPA2_LEAST, WPA3_LEAST):
            self.refused(t.PASS, least, open_one)
        for kind in KINDS.values():
            self.refused_by_open(Point(self.bridge, **kind))
        self.assertApart(SECURITY, 210, self.offered("", OPEN, t.beacon(b"", bssid=t.AP), False))  # WEP

    def refused_by_open(self, ap):
        out = self.offered("", OPEN, ap.beacon(), False)
        self.assertEqual(t.frames(out), [])
        self.assertApart(SECURITY, 205, out)

    def test_open(self):
        out = self.offered("", OPEN, t.beacon(b"", bssid=t.AP, privacy=False), False)
        auth, = t.frames(out)
        self.assertEqual((auth[0], auth[24:30]), (AUTH, b"\0\0\1\0\0\0"))
        out = self.bridge.receive(t.mgmt(AUTH, b"\0\0\2\0\0\0", sa=t.AP, bssid=t.AP))
        assoc, = t.frames(out)
        self.assertNotIn(48, t.elements(assoc[28:]))
        out = self.bridge.receive(t.mgmt(0x10, struct.pack("<HHH", 1, 0, 0xC001), sa=t.AP, bssid=t.AP))
        self.assertEqual([e for e, _ in events(out)], [CONNECTED])
        link = self.bridge.link()
        self.assertEqual((link.state, link.wpa3, link.only), (JOINED, 0, 0))
        self.assertEqual(self.bridge.call("E", t.AP + t.STA + b"\x08\0" + bytes(40))[0][1][1], 1)
        out = self.bridge.receive(bytes([8, 2, 0, 0]) + t.STA + t.AP + OTHER + b"\0\0" + t.SNAP + b"\x08\0" + b"data")
        self.assertEqual([d for k, d in out if k == "P"], [t.STA + OTHER + b"\x08\0data"])
        self.leave()

    def test_wpa3_and_nothing_less(self):
        for akms in ((PSK,), (PSK_SHA256,), (PSK, PSK_SHA256)):
            self.refused(t.PASS, WPA3_LEAST, Point(self.bridge, akms, CAPABLE).beacon())
        known = {}
        for name in ("WPA3, loop", "WPA3, hash to element", "both, loop"):
            ap = Point(self.bridge, **KINDS[name])
            ap.known = known
            self.bridge.spoil()
            self.bridge.connect(t.SSID, t.PASS, WPA3_LEAST)
            ap.associate()
            ap.handshake()
            link = self.bridge.link()
            self.assertEqual((link.state, link.wpa3, link.only), (JOINED, 1, name[0] == "W"))
            self.leave()


class WrongPassword(Joining):
    WRONG = "correct horse batterz"

    def test_wpa2_and_the_access_point_ends_it(self):
        for kind in (WPA2, WPA2_PMF, KINDS["WPA2, SHA-256"]):
            ap = self.point(self.WRONG, **kind)
            ap.associate()
            for _ in range(3):
                self.assertFalse(ap.message2())
            out = ap.give(ap.mgmt(DEAUTH, b"\x0f\0"))
            self.assertApart(PASSWORD, 15, out)

    def test_wpa2_and_the_access_point_falls_silent(self):
        ap = self.point(self.WRONG)
        ap.associate()
        self.assertFalse(ap.message2())
        self.assertApart(PASSWORD, 204, self.bridge.tick(6000))

    def test_wpa3(self):
        for kind in (LOOP, HASH):
            ap = self.point(self.WRONG, **kind)
            self.assertFalse(ap.sae_confirmed(ap.answer(ap.scan())))
            out = ap.give(ap.auth(2, w.STATUS_CHALLENGE))
            self.assertEqual(t.frames(out), [])
            self.assertApart(PASSWORD, 202, out)

    def test_wpa3_with_a_point_that_goes_on_anyway(self):
        """The station checks for itself: a point without the password is not joined."""
        for kind in (LOOP, HASH):
            ap = self.point(self.WRONG, **kind)
            ap.answer(ap.scan())
            out = ap.give(ap.auth(2, 0, ap.sae.confirm()))
            self.assertEqual(t.frames(out), [])
            self.assertApart(PASSWORD, 202, out)


class Handshake(Joining):
    def test_message_3_again(self):
        """No key is installed twice, no packet number used twice (CVE-2017-13077 and after)."""
        for kind in (WPA2, WPA2_PMF, LOOP, HASH):
            with self.subTest(kind=kind):
                self.fresh()
                ap = self.point(**kind)
                ap.associate()
                self.assertTrue(ap.message2())
                frame = ap.eapol(ap.third())
                out = ap.give(frame)
                self.assertEqual(sorted(keys(out)), sorted(ap.installed()))
                ap.tk, ap.pn, ap.heard_pn, ap.group_pn = ap.ptk[32:48], 0, 0, 5
                self.exchange(ap)
                self.exchange(ap)
                # The same frame, in the clear and under the key.
                self.assertEqual(ap.give(frame), [])
                self.assertEqual(ap.give(ap.eapol(ap.third(replay=ap.replay), encrypted=True)), [])
                # Sent again by a point that missed message 4: only an answer.
                for encrypted in (False, True):
                    out = ap.give(ap.eapol(ap.third(), encrypted))
                    ap.fourth(out, encrypted=True)
                    self.assertEqual((keys(out), events(out)), ([], []))
                    self.exchange(ap)
                self.leave()

    def test_message_4_lost(self):
        """Without an acknowledgement there are no keys yet. They come with the next message 3."""
        ap = self.point()
        ap.associate()
        ap.message2()
        self.bridge.spoil(unheard=True)
        out = ap.give(ap.eapol(ap.third()))
        ap.fourth(out)
        self.assertEqual((keys(out), events(out)), ([], []))
        self.bridge.spoil()
        out = ap.give(ap.eapol(ap.third()))
        ap.fourth(out)
        self.assertEqual(keys(out), ap.installed())
        self.assertEqual(events(out), [(CONNECTED, 0)])

    def test_wrong_mic(self):
        for kind in (WPA2, KINDS["WPA2, SHA-256"], HASH):
            with self.subTest(kind=kind):
                self.fresh()
                ap = self.point(**kind)
                ap.associate()
                ap.message2()
                for bit in (0, 127):
                    frame = bytearray(ap.third())
                    frame[81 + bit // 8] ^= 1 << bit % 8
                    self.assertEqual(ap.give(ap.eapol(bytes(frame))), [])
                self.assertEqual(ap.give(ap.eapol(ap.third(kck=bytes(16)))), [])
                # Neither the counter nor the state moved.
                out = ap.give(ap.eapol(ap.third(replay=ap.replay)))
                self.assertEqual(sorted(keys(out)), sorted(ap.installed()))
                self.leave()

    def test_wrong_key_data(self):
        """A true MIC over keys that do not unwrap, or over other elements than the beacon's."""
        ap = self.point(**WPA2_PMF)
        ap.associate()
        ap.message2()
        wrapped = bytearray(t.key_wrap(ap.ptk[16:32], t.pad_key_data(ap.key_data())))
        wrapped[20] ^= 1
        info = t.PAIRWISE | t.INSTALL | t.ACK | t.MIC | t.SECURE | t.ENCRYPTED
        out = ap.give(ap.eapol(ap.key(info, bytes(wrapped), ap.anonce, kck=ap.ptk[:16])))
        self.assertEqual(out, [])
        out = ap.give(ap.eapol(ap.third(rsn([PSK], 0) + t.gtk_kde(1, ap.gtk))))
        self.assertEqual(keys(out), [])
        self.assertEqual(self.bridge.link().state, APART)

    def test_other_nonce_in_message_3(self):
        ap = self.point()
        ap.associate()
        ap.message2()
        ap.anonce = bytes(32)
        out = ap.give(ap.eapol(ap.third()))
        self.assertEqual(keys(out), [])

    def test_new_pairwise_key(self):
        """A second handshake under the first key."""
        for kind in (WPA2, HASH):
            ap = self.online(**kind)
            self.exchange(ap)
            ap.anonce = bytes(range(32))
            self.assertTrue(ap.message2(encrypted=True))
            out = ap.give(ap.eapol(ap.third(), encrypted=True))
            ap.fourth(out, encrypted=True)
            # The group key is the one it has.
            self.assertEqual(keys(out), ap.installed()[-2:-1])
            ap.tk, ap.pn, ap.heard_pn = ap.ptk[32:48], 0, 0
            self.exchange(ap)
            self.leave()


class GroupKey(Joining):
    def test_renewal(self):
        for kind in (WPA2, WPA2_PMF, KINDS["WPA2, SHA-256"], LOOP, HASH):
            with self.subTest(kind=kind):
                self.fresh()
                ap = self.online(**kind)
                for turn in range(1, 4):
                    ap.gtk, ap.gtk_id = bytes([turn]) * 16, 1 + turn % 2
                    ap.igtk, ap.igtk_id = bytes([0x80 | turn]) * 16, 4 + turn % 2
                    out, answers = ap.renew_group()
                    self.assertEqual(answers, 1)
                    self.assertEqual(sorted(keys(out)), sorted(k for k in ap.installed() if not k[0]))
                    ap.group_pn = 5
                    self.exchange(ap)
                self.leave()

    def test_the_same_again(self):
        """Answered, but the count of heard packets stays."""
        ap = self.online(**HASH)
        self.exchange(ap)
        for _ in range(2):
            out, answers = ap.renew_group()
            self.assertEqual((keys(out), answers), ([], 1))
        # An old message.
        self.assertEqual(ap.renew_group(replay=ap.replay)[0], [])

    def test_forged(self):
        ap = self.online(**WPA2_PMF)
        ap.gtk = bytes(16)
        self.assertEqual(ap.renew_group(kck=bytes(16))[0], [])
        self.assertEqual(ap.renew_group(wrapped=bytes(64)), ([], 0))
        out, answers = ap.renew_group()
        self.assertEqual(answers, 1)
        # A true one without a key in it is the end.
        out, answers = ap.renew_group(data=b"\xdd\x04\0\x0f\xac\1")
        self.assertEqual((keys(out), events(out)), ([], [(DISCONNECTED, 1)]))


class Again(Joining):
    def test_rejoin(self):
        """WPA2 keeps the key from the password. WPA3 keeps the one it agreed on."""
        for kind in (WPA2, WPA2_PMF, LOOP, HASH):
            with self.subTest(kind=kind):
                self.fresh()
                ap = self.online(**kind)
                for _ in range(2):
                    self.leave()
                    self.assertEqual(self.bridge.call("J"), [("B", b"\1")])
                    body = ap.scan()
                    self.assertEqual(body, b"\0\0\1\0\0\0")
                    ap.accept(ap.authenticate(body))
                    self.assertEqual(len(ap.pmkid), 16 if ap.akm == SAE else 0)
                    out = ap.handshake()
                    # The same group key as before, and it has to be there again.
                    self.assertEqual(sorted(keys(out)), sorted(ap.installed()))
                    self.exchange(ap)
                self.leave()

    def test_sent_away_and_back(self):
        """Whatever ended it, the keys come back."""
        for kind in (WPA2, HASH):
            for reason in (2, 3, 7, 15):
                with self.subTest(kind=kind, reason=reason):
                    self.fresh()
                    ap = self.online(**kind)
                    frame = ap.mgmt(DEAUTH, bytes([reason, 0]))
                    if ap.pmf:
                        ap.mgmt_pn += 1
                        frame = protect(ap.tk, ap.mgmt_pn, frame)
                    self.assertApart(SENT_AWAY, reason, ap.give(frame))
                    self.bridge.call("J")
                    ap.accept(ap.authenticate())
                    self.assertEqual(sorted(keys(ap.handshake())), sorted(ap.installed()))
                    self.leave()

    def test_forgotten_by_the_access_point(self):
        """It does not know the cached key: refused once, then a full exchange."""
        ap = self.online(**HASH)
        self.leave()
        self.bridge.call("J")
        ap.authenticate()
        out = ap.give(ap.mgmt(0x10, struct.pack("<HHH", 0x11, 53, 0xC001)))
        self.assertApart(NO_LUCK, 203, out)
        self.bridge.call("J")
        body = ap.scan()
        self.assertEqual(body[:2], b"\3\0")
        ap.accept(ap.authenticate(body))
        self.assertEqual(ap.pmkid, b"")
        ap.handshake()

    def test_other_password(self):
        """The key of the old one is not used."""
        for kind in (WPA2, HASH):
            self.online(**kind)
            self.leave()
            ap = self.online(password="another horse", **kind)
            self.exchange(ap)
            self.leave()

    def online(self, password=t.PASS, **k):
        ap = Point(self.bridge, password=password, **k)
        self.bridge.connect(t.SSID, password)
        body = ap.scan()
        self.assertEqual(body[:2], b"\3\0" if ap.akm == SAE else b"\0\0")
        ap.accept(ap.authenticate(body))
        self.assertEqual(events(ap.handshake()), [(CONNECTED, 0)])
        return ap

    def test_stop_and_start(self):
        for _ in range(3):
            self.online(**HASH)
            self.fresh()

    def test_transition_disable(self):
        """A point of both kinds says that all of the network has WPA3: from then on nothing less."""
        ap = self.point(**KINDS["both, hash to element"])
        ap.associate()
        ap.message2()
        data = ap.key_data() + bytes([0xDD, 5, 0x50, 0x6F, 0x9A, 0x20, 1])
        ap.fourth(ap.give(ap.eapol(ap.third(data))))
        self.assertTrue(self.bridge.facts().wpa3_only)
        self.assertTrue(self.bridge.link().only)
        self.leave()
        self.bridge.call("J")
        false = Point(self.bridge, bssid=OTHER)
        self.bridge.receive(false.beacon())
        self.assertApart(SECURITY, 210, self.bridge.tick(1500))


class Exchange(Joining):
    """What an access point may send during SAE."""

    def test_token(self):
        for kind in (LOOP, HASH):
            for size in (1 if kind is HASH else 3, 32, 250):
                ap = self.point(**kind)
                first = ap.scan()
                token = bytes(range(size))
                body = bytes([255, size + 1, 93]) + token if ap.h2e else token
                out = t.frames(ap.give(ap.auth(1, w.STATUS_TOKEN, b"\x13\0" + body)))
                again = ap.ours(out[0], AUTH)
                self.assertEqual(ap.commit_of(again, token), ap.commit_of(first))
                self.assertTrue(ap.sae_confirmed(ap.answer(again, token)))
                out = ap.give(ap.auth(2, 0, ap.sae.confirm()))
                ap.pmk = ap.sae.pmk
                ap.accept(ap.ours(t.frames(out)[0], ASSOC))
                ap.handshake()
                self.fresh()

    def test_token_without_room(self):
        """Any size, and the bridge's memory checker looks on."""
        for kind in (LOOP, HASH):
            for size in range(7):
                ap = self.point(**kind)
                ap.scan()
                out = ap.give(ap.auth(1, w.STATUS_TOKEN, b"\x13\0\xff\x20\x5d\0\0"[:size]))
                if size < 5 or ap.h2e:
                    self.assertApart(NO_LUCK, 202, out)
                else:
                    self.leave()

    def refused(self, kind, change, silent=False):
        ap = self.point(**kind)
        body = ap.scan()
        ap.sae = w.Sae(ap.password, t.SSID, ap.bssid, t.STA, ap.h2e)
        ap.sae.process(ap.commit_of(body))
        out = ap.give(ap.auth(1, ap.status, change(ap, ap.sae.commit, body)))
        if silent:
            self.assertEqual(out, [])
            self.leave()
        else:
            self.assertEqual(t.frames(out), [])
            self.assertApart(NO_LUCK, 202, out)

    def test_bad_commits(self):
        P, N = w.P, w.N
        good = b"\x13\0"
        point = lambda x, y: x.to_bytes(32, "big") + y.to_bytes(32, "big")
        changes = {
            "another group": lambda ap, c, b: b"\x14\0" + c,
            "scalar 0": lambda ap, c, b: good + bytes(32) + c[32:],
            "scalar 1": lambda ap, c, b: good + bytes(31) + b"\1" + c[32:],
            "scalar n": lambda ap, c, b: good + N.to_bytes(32, "big") + c[32:],
            "off the curve": lambda ap, c, b: good + c[:-1] + bytes([c[-1] ^ 1]),
            "zeros": lambda ap, c, b: good + c[:32] + bytes(64),
            "x above p": lambda ap, c, b: good + c[:32] + point(P, 1),
            "y above p": lambda ap, c, b: good + c[:32] + point(5, w.root(w.right(5)) + P),
            "too short": lambda ap, c, b: good + c[:-1],
            "nothing": lambda ap, c, b: b"",
        }
        for kind in (LOOP, HASH):
            for name, change in changes.items():
                with self.subTest(name, h2e=kind is HASH):
                    if name == "y above p" and w.root(w.right(5)) + P >> 256:
                        continue
                    self.refused(kind, change)

    def test_own_commit_back(self):
        """A reflection is not even answered."""
        for kind in (LOOP, HASH):
            self.refused(kind, lambda ap, c, b: b[6:], silent=True)

    def test_downgrade_of_the_group(self):
        """A list of refused groups that has ours in it."""
        self.refused(HASH, lambda ap, c, b: b"\x13\0" + c + b"\xff\3\x5c\x13\0")

    def test_every_short_answer(self):
        """Cut anywhere, message by message."""
        for size in list(range(0, 98, 7)) + [97]:
            ap = self.point(**HASH)
            body = ap.scan()
            ap.sae = w.Sae(ap.password, t.SSID, ap.bssid, t.STA, True)
            ap.sae.process(ap.commit_of(body))
            out = ap.give(ap.auth(1, 126, (b"\x13\0" + ap.sae.commit)[:size]))
            self.assertApart(NO_LUCK, 202, out)
        for size in range(0, 34, 3):
            ap = self.point(**HASH)
            ap.answer(ap.scan())
            out = ap.give(ap.auth(2, 0, ap.sae.confirm()[:size]))
            self.assertApart(PASSWORD, 202, out)


class Protected(Joining):
    """The keys for management frames are the ones that the access point has."""

    def test_ends(self):
        for kind in (WPA2_PMF, HASH):
            ap = self.online(**kind)
            aes = t.AES128(ap.igtk)
            clear = ap.mgmt(DEAUTH, b"\3\0")
            everybody = ap.mgmt(DEAUTH, b"\3\0", da=EVERYONE)
            for frame in (clear, everybody, w.bip(t.AES128(bytes(16)), ap.igtk_id, 9, everybody),
                          w.bip(aes, ap.igtk_id, 0, everybody), protect(bytes(16), 1, clear)):
                self.assertEqual(ap.give(frame), [])
            self.assertApart(SENT_AWAY, 3, ap.give(w.bip(aes, ap.igtk_id, 1, everybody)))
            ap = self.online(**kind) if kind is WPA2_PMF else self.back(ap)
            self.assertApart(SENT_AWAY, 7, ap.give(protect(ap.tk, 1, ap.mgmt(DISASSOC, b"\7\0"))))
            self.fresh()

    def back(self, ap):
        self.bridge.call("J")
        ap.accept(ap.authenticate())
        ap.handshake()
        return ap

    def test_our_own_end(self):
        ap = self.online(**HASH)
        out = self.bridge.call("D")
        self.assertEqual(reveal(ap.tk, t.frames(out)[0]), b"\x08\0")

    def test_without_protection(self):
        ap = self.online()
        self.assertApart(SENT_AWAY, 6, ap.give(ap.mgmt(DEAUTH, b"\6\0")))


class Trouble(Joining):
    def test_generator_stands_still(self):
        """No commit and no nonce from it."""
        ap = self.point(**HASH)
        self.bridge.receive(ap.beacon())
        self.bridge.spoil(stuck=True)
        out = self.bridge.tick(1500)
        self.assertFalse([f for f in t.frames(out) if f[24:26] == b"\3\0"])
        self.bridge.spoil()
        self.assertGreater(self.bridge.facts().stuck, 0)
        self.bridge.tick(5000)
        ap = self.point()
        ap.associate()
        self.bridge.spoil(stuck=True)
        out = ap.give(ap.eapol(ap.key(t.PAIRWISE | t.ACK, nonce=ap.anonce)))
        self.assertEqual([f[0] for f in t.frames(out)], [DEAUTH])
        self.assertApart(NO_LUCK, 1, out)

    def test_two_nonces_differ(self):
        seen = set()
        for _ in range(3):
            ap = self.point()
            ap.associate()
            seen.add(ap.message1()[0]["nonce"])
            self.leave()
        self.assertEqual(len(seen), 3)

    def test_no_memory(self):
        """One request for memory fails, in turn. The next join works. The loop
        has 300 of them, 40 rounds that are alike, so there it is not each."""
        for kind, step, least in (WPA2_PMF, 1, 3), (HASH, 1, 60), (LOOP, 17, 15):
            failed = 0
            for n in range(1, 400, step):
                self.fresh()
                self.bridge.spoil(fails=n)
                ap = self.point(**kind)
                try:
                    ap.associate()
                    ap.handshake()
                except (AssertionError, IndexError):
                    failed += 1
                reached = not self.bridge.facts().fails_left
                self.bridge.spoil()
                if self.bridge.link().state != APART:
                    self.bridge.call("D")
                self.after(ap)
                if not reached:
                    break
            self.assertFalse(reached)
            self.assertGreaterEqual(failed, least)

    def after(self, ap):
        self.bridge.connect(t.SSID, t.PASS)
        ap.associate()
        self.assertEqual(sorted(keys(ap.handshake())), sorted(ap.installed()))
        self.leave()

    def test_no_memory_to_start(self):
        """It has all or says no. The stop comes in both cases, as from vs_stop()."""
        blocks, failed = self.bridge.facts().blocks, 0
        for n in range(1, 20):
            self.stop()
            self.bridge.spoil(fails=n)
            (_, started), = self.bridge.call("I", t.STA + struct.pack("<I", 1))
            facts = self.bridge.facts()
            self.bridge.spoil()
            if started == b"\1":
                self.assertEqual(facts.blocks, blocks)
            failed += started == b"\0"
            if facts.fails_left:
                break
        self.assertEqual(started, b"\1")
        self.assertGreater(failed, 0)

    def test_noise(self):
        """Frames with a few octets changed, at each step."""
        rand = random.Random(7)
        for turn in range(60):
            kind = (WPA2_PMF, LOOP, HASH)[turn % 3]
            ap = Point(self.bridge, **kind)
            give = ap.give

            def spoiled(frame):
                bad = bytearray(frame)
                for _ in range(rand.randrange(1, 4)):
                    bad[rand.randrange(24, len(bad))] = rand.randrange(256)
                give(bytes(bad[:rand.randrange(24, len(bad) + 1)]) if rand.random() < .3 else bytes(bad))
                return give(frame)

            ap.give = spoiled
            self.bridge.connect(t.SSID, t.PASS)
            try:
                ap.associate()
                ap.handshake()
            except (AssertionError, IndexError, KeyError, struct.error):
                pass
            if self.bridge.link().state != APART:
                self.bridge.call("D")
            self.fresh()

    def test_memory(self):
        """What a join asks for at most, in the kernel's blocks but with a
        pointer of 8 octets. A block that stays or a table too many shows here."""
        for kind, most in (WPA2_PMF, 600), (LOOP, 5400), (HASH, 5400):
            self.fresh()
            self.bridge.facts()
            self.online(**kind)
            self.assertLess(self.bridge.facts().peak, most)


class Numbers(unittest.TestCase):
    """The arithmetic under SAE against Python's."""
    EDGES = [0, 1, 2, 3, w.P - 2, w.P - 1, w.P, w.P + 1, w.N - 1, w.N, 2**255, 2**256 - 1, 2**256, 2**383, 2**384 - 1]

    @classmethod
    def setUpClass(cls):
        cls.bridge = Bridge()

    @classmethod
    def tearDownClass(cls):
        cls.bridge.close()

    def ask(self, what, *numbers):
        (kind, data), = self.bridge.call("N", what.encode() + b"".join(n.to_bytes(48, "big") for n in numbers))
        return data if kind == "N" else None

    def number(self, what, *numbers):
        data = self.ask(what, *numbers)
        return None if data is None else int.from_bytes(data, "big")

    def values(self, seed, count=40, bits=384):
        rand = random.Random(seed)
        return [e for e in self.EDGES if e >> bits == 0] + [rand.getrandbits(rand.randrange(1, bits + 1)) for _ in range(count)]

    def test_whole(self):
        top = 2**384
        for a in self.values(1):
            self.assertEqual(self.ask("0", a), bytes([1 + (a == 0) + 2 * (a == 1) + 4 * (a & 1)]))
            size = (a.bit_length() + 7) // 8
            self.assertEqual(self.ask("b", a), a.to_bytes(size, "big"))
            self.assertEqual(self.ask("B", a), a.to_bytes(32, "big") if size <= 32 else None)
            for by in (0, 1, 31, 32, 33, 255, 383):
                self.assertEqual(self.number(">", a, by), a >> by)
            self.assertIsNone(self.number(">", a, 384))
        for a, b in zip(self.values(2), reversed(self.values(3))):
            self.assertEqual(self.number("a", a, b), a + b if a + b < top else None)
            self.assertEqual(self.number("s", a, b), a - b if a >= b else None)
            self.assertEqual(self.ask("c", a, b), bytes([1 + (a > b) - (a < b)]))
            self.assertEqual(self.ask("c", a, a), b"\1")
            self.assertIsNone(self.number("r", a, 2**383))
            for m in (w.P, w.N, w.N - 1, b >> 1):
                self.assertEqual(self.number("r", a, m), a % m if m else None)
                self.assertEqual(self.number("A", a >> 1, b >> 1, m), ((a >> 1) + (b >> 1)) % m if m else None)

    def test_field(self):
        P = w.P
        for a, b in zip(self.values(4, bits=256), reversed(self.values(5, bits=256))):
            self.assertEqual(self.number("m", a, b, P), a * b % P)
            self.assertEqual(self.number("q", a, P), a * a % P)
            self.assertEqual(self.number("e", a, b, P), pow(a, b, P))
            self.assertEqual(self.number("i", a, P), pow(a, -1, P) if a % P else None)
            self.assertEqual(self.number("y", a), w.right(a) % P)
            kind = pow(a, (P - 1) // 2, P)
            self.assertEqual(self.ask("l", a, P), bytes([{0: 1, 1: 2, P - 1: 0}[kind]]))
        # Another modulus, or a number too wide.
        for what in "mqei":
            self.assertIsNone(self.number(what, 5, *[5] * (what in "me"), w.N))
            self.assertIsNone(self.number(what, 2**256, *[5] * (what in "me"), P))

    def test_points(self):
        points = [None] + [w.times(k, w.G) for k in (1, 2, 3, w.N - 1, w.N - 2, 0x1234567890ABCDEF)]
        pack = lambda p: w.pack(p) if p else bytes(64)

        def ask(what, *data):
            (kind, out), = self.bridge.call("N", bytes([128 + ord(what)]) + b"".join(data))
            return out if kind == "N" else None

        for p in points:
            self.assertEqual(ask("-", pack(p)), pack(p and (p[0], -p[1] % w.P)))
            for q in points:
                self.assertEqual(ask("+", pack(p), pack(q)), pack(w.add(p, q)))
                self.assertEqual(ask("=", pack(p), pack(q)), bytes([p != q]))
            for k in (1, 2, w.N - 1, random.Random(6).randrange(w.N)):
                self.assertEqual(ask("*", pack(p), k.to_bytes(32, "big")), pack(p and w.times(k, p)))
            for k in (0, w.N, 2**256 - 1):
                self.assertIsNone(ask("*", pack(p), k.to_bytes(32, "big")))
        self.assertIsNone(ask("-", w.pack((w.G[0], w.G[1] ^ 1))))


if __name__ == "__main__":
    unittest.main()
