"""WPA3-Personal: an access point with SAE, management frame protection
and SA Query against the native station.

The access point's arithmetic is wifi_wpa3.py's and test_wifi.py's; none
of it is shared with the C code. Nothing here opens a network or device.
"""
import functools
import struct
import unittest

import test_wifi as t
import wifi_wpa3 as w

w.element_direct = functools.lru_cache(None)(w.element_direct)
w.element_hunted = functools.lru_cache(None)(w.element_hunted)

SAE_STATE = 8
AUTH, DEAUTH, DISASSOC, ACTION = 0xB0, 0xC0, 0xA0, 0xD0
EVERYONE = b"\xff" * 6
RSNX = bytes([244, 1, 0x20])
ONLY_H2E = bytes([50, 1, 0xFB])


def rsn(akms, capabilities, group_mgmt=True):
    """CCMP with these AKMs, and BIP-CMAC-128 named or left to the default."""
    body = bytes([1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, len(akms), 0])
    body += b"".join(bytes([0, 0x0F, 0xAC, a]) for a in akms) + bytes([capabilities, 0])
    if group_mgmt:
        body += bytes([0, 0, 0, 0x0F, 0xAC, 6])
    return bytes([48, len(body)]) + body


WPA3 = rsn([8], 0xC0)
TRANSITION = rsn([2, 8], 0x80, group_mgmt=False)


def protect(tk, pn, frame):
    """CCMP over a unicast robust management frame, 12.5.3."""
    head = bytes([frame[0], frame[1] | 0x40]) + frame[2:24]
    aad = bytes([head[0], head[1] & ~0x38 & 0xFF]) + head[4:22] + bytes([head[22] & 15, 0])
    p = pn.to_bytes(6, "big")
    cipher, mic = t.ccm(tk, b"\x10" + head[10:16] + p, aad, frame[24:])
    return head + bytes([p[5], p[4], 0, 0x20, p[3], p[2], p[1], p[0]]) + cipher + mic


def reveal(tk, frame):
    assert frame[1] & 0x40 and frame[27] == 0x20, "a management frame in the clear"
    head, ext, rest = frame[:24], frame[24:32], frame[32:]
    aad = bytes([head[0], head[1] & ~0x38 & 0xFF]) + head[4:22] + bytes([head[22] & 15, 0])
    pn = bytes([ext[7], ext[6], ext[5], ext[4], ext[1], ext[0]])
    plain = t.ccm(tk, b"\x10" + head[10:16] + pn, aad, rest[:-8], decrypt=True, tag=rest[-8:])
    assert plain is not None, "a management frame under another key"
    return plain


def mic(kck, frame):
    return w.cmac(t.AES128(kck), frame[:81] + bytes(16) + frame[97:])


def igtk_kde(key_id, ipn, igtk):
    return bytes([0xDD, 28, 0, 0x0F, 0xAC, 9]) + struct.pack("<H", key_id) + ipn.to_bytes(
        6, "little") + igtk


class Wpa3Point(t.AccessPoint):
    def __init__(self, bridge, password=t.PASS, element=WPA3, h2e=True, only=False, bssid=t.AP):
        super().__init__(bridge, password)
        self.password, self.element, self.h2e, self.only = password, element, h2e or only, only
        self.rsnx = RSNX if h2e else b""
        self.igtk, self.igtk_id, self.ipn = bytes(range(0xC0, 0xD0)), 4, 0
        self.bssid, self.mgmt_pn = bssid, 0
        self.secret = (0x1234567, 0x89ABCDE)

    def beacon(self):
        extra = ONLY_H2E if self.only else b""
        return t.beacon(self.element + self.rsnx + extra, bssid=self.bssid)

    def mgmt(self, kind, body, da=t.STA):
        return t.mgmt(kind, body, da=da, sa=self.bssid, bssid=self.bssid)

    def auth(self, transaction, status, body=b""):
        return self.mgmt(AUTH, struct.pack("<HHH", 3, transaction, status) + body)

    def give(self, frame, **k):
        return self.bridge.receive(frame, **k)

    def scan(self, *others):
        """Beacon until the station has something to send: its commit."""
        for _ in range(600):
            if self.bridge.channel == t.CHANNEL and self.bridge.state() == t.SCANNING:
                for frame, rssi in others:
                    self.bridge.receive(frame, rssi=rssi)
                self.give(self.beacon())
            sent = t.frames(self.bridge.tick(130))
            if sent:
                assert len(sent) == 1
                return sent[0]
            if self.bridge.state() == t.IDLE:
                break
        raise AssertionError("no commit")

    def compute(self):
        """Ticks until the station sends the next frame."""
        for _ in range(400):
            sent = t.frames(self.bridge.tick(1))
            if sent:
                assert len(sent) == 1
                return sent[0]
        raise AssertionError("the station fell silent")

    @property
    def status(self):
        return w.STATUS_H2E if self.h2e else 0

    def commit_of(self, frame, token=b""):
        assert frame[0] == AUTH and frame[4:10] == frame[16:22] == self.bssid
        assert frame[24:30] == struct.pack("<HHH", 3, 1, self.status)
        assert frame[30:32] == b"\x13\0"
        body = frame[32:]
        if self.h2e:
            assert body[96:] == (bytes([255, len(token) + 1, 93]) + token if token else b"")
            return body[:96]
        assert body[:len(token)] == token and len(body) == len(token) + 96
        return body[len(token):]

    def confirm_of(self, frame, count):
        assert frame[0] == AUTH and frame[24:30] == struct.pack("<HHH", 3, 2, 0)
        assert len(frame) == 64 and frame[30:32] == struct.pack("<H", count)
        return frame[30:]

    def begin(self, frame):
        """Our side of the exchange that this commit starts."""
        self.sae = w.Sae(self.password, t.SSID, self.bssid, t.STA, self.h2e, self.secret)
        self.sae.process(self.commit_of(frame))
        self.answer = self.auth(1, self.status, b"\x13\0" + self.sae.commit)

    def sae_exchange(self):
        """Up to our confirm. Returns what the station answers to it."""
        self.begin(self.scan())
        assert self.give(self.answer) == []
        confirm = self.confirm_of(self.compute(), 1)
        if not self.sae.genuine(confirm):
            return None
        self.pmk = self.sae.pmk
        return self.give(self.auth(2, 0, self.sae.confirm()))

    def associate(self):
        out = self.sae_exchange()
        assert out is not None, "the passwords differ"
        self.accept(t.frames(out))

    def accept(self, sent):
        assert len(sent) == 1 and sent[0][0] == 0
        found = t.elements(sent[0][28:])
        assert found[0] == t.SSID
        want = rsn([8], 0xC0)[2:-6] + b"\1\0" + self.sae.pmkid + bytes([0, 0x0F, 0xAC, 6])
        assert found[48] == want, found[48].hex()
        assert found.get(244) == (b"\x20" if self.h2e else None)
        assert 0xFB not in found[1]
        self.sta_rsn = bytes([48, len(want)]) + want + (RSNX if self.h2e else b"")
        assert t.frames(self.give(self.mgmt(0x10, struct.pack("<HHH", 0x11, 0, 0xC001)))) == []
        assert self.bridge.state() == t.HANDSHAKE

    # Keys: descriptor version 0, AES-CMAC and the SHA-256 KDF.
    def key(self, info, data=b"", nonce=bytes(32), kck=None, replay=None, version=0):
        if replay is None:
            self.replay += 1
            replay = self.replay
        frame = t.eapol_key(info | version, replay, nonce, data, rsc=(5).to_bytes(8, "little"))
        if kck:
            frame = frame[:81] + mic(kck, frame) + frame[97:]
        return frame

    def message1(self, **k):
        return self.sent_eapol(self.give(self.eapol(self.key(t.PAIRWISE | t.ACK, nonce=self.anonce,
                                                             **k))))

    def derive(self, snonce):
        data = min(self.bssid, t.STA) + max(self.bssid, t.STA)
        data += min(self.anonce, snonce) + max(self.anonce, snonce)
        self.ptk = w.kdf(self.pmk, b"Pairwise key expansion", data, 48)

    def key_data(self):
        return (self.element + self.rsnx + t.gtk_kde(self.gtk_id, self.gtk)
                + igtk_kde(self.igtk_id, self.ipn, self.igtk))

    def message3(self, data=None, encrypted=False, **k):
        data = t.key_wrap(self.ptk[16:32], t.pad_key_data(self.key_data() if data is None else data))
        k.setdefault("kck", self.ptk[:16])
        return self.give(self.eapol(self.key(t.PAIRWISE | t.INSTALL | t.ACK | t.MIC | t.SECURE
                                             | t.ENCRYPTED, data, self.anonce, **k), encrypted))

    def message2(self):
        m2 = self.message1()
        assert len(m2) == 1 and m2[0]["info"] == t.PAIRWISE | t.MIC
        assert m2[0]["data"] == self.sta_rsn
        self.derive(m2[0]["nonce"])
        assert mic(self.ptk[:16], m2[0]["raw"]) == m2[0]["mic"]

    def handshake(self):
        self.message2()
        out = self.message3()
        m4 = self.sent_eapol(out)
        assert len(m4) == 1 and m4[0]["info"] == t.PAIRWISE | t.MIC | t.SECURE
        assert mic(self.ptk[:16], m4[0]["raw"]) == m4[0]["mic"]
        self.tk = self.ptk[32:]
        return out

    def group(self, data):
        """Group message 1. Returns whether the station answered."""
        frame = self.key(t.ACK | t.MIC | t.SECURE | t.ENCRYPTED,
                         t.key_wrap(self.ptk[16:32], t.pad_key_data(data)), kck=self.ptk[:16])
        out = self.give(self.eapol(frame, encrypted=True))
        m2 = self.sent_eapol(out, encrypted=True)
        assert all(m["info"] == t.MIC | t.SECURE and mic(self.ptk[:16], m["raw"]) == m["mic"]
                   for m in m2)
        return out, len(m2)

    # Management frames after the handshake.
    def secret_mgmt(self, kind, body):
        self.mgmt_pn += 1
        return protect(self.tk, self.mgmt_pn, self.mgmt(kind, body))

    def broadcast(self, kind, body, ipn, key=None, key_id=None):
        return w.bip(t.AES128(key or self.igtk), key_id or self.igtk_id, ipn,
                     self.mgmt(kind, body, da=EVERYONE))


class Wpa3Test(unittest.TestCase):
    def setUp(self):
        self.bridge = t.Bridge()

    def tearDown(self):
        self.bridge.close()

    def point(self, password=t.PASS, **k):
        ap = Wpa3Point(self.bridge, **k)
        self.bridge.connect(t.SSID, password)
        return ap

    def online(self, **k):
        ap = self.point(**k)
        ap.associate()
        self.assertEqual(t.events(ap.handshake()), [(t.CONNECTED, 0)])
        return ap

    def assertIgnored(self, ap, *sent, **k):
        for frame in sent:
            self.assertEqual(ap.give(frame, **k), [])


class Join(Wpa3Test):
    def exchange_data(self, ap):
        ip = bytes(range(28))
        out = ap.give(ap.data_frame(b"\x08\x00" + ip, ap.tk))
        self.assertEqual(out, [("P", t.ether(t.STA, t.PEER, 0x0800, ip))])
        out = self.bridge.call("E", t.ether(t.PEER, t.STA, 0x0800, ip))
        self.assertEqual(t.ccmp_decrypt(ap.tk, t.frames(out)[0])[2], t.SNAP + b"\x08\x00" + ip)

    def test_every_kind(self):
        """Hash-to-element or not, WPA3-only or transition."""
        for element in (WPA3, TRANSITION, rsn([8], 0xC0, group_mgmt=False), rsn([8, 2], 0xC0)):
            for h2e, only in ((True, False), (False, False), (True, True), (False, True)):
                with self.subTest(element=element.hex(), h2e=h2e, only=only):
                    ap = self.point(element=element, h2e=h2e, only=only)
                    ap.associate()
                    out = ap.handshake()
                    self.assertEqual([d for k, d in out if k == "K"],
                                     [bytes([1, 0]) + ap.tk, bytes([0, ap.gtk_id]) + ap.gtk])
                    self.assertEqual(t.events(out), [(t.CONNECTED, 0)])
                    self.exchange_data(ap)
                    self.bridge.call("D")

    def test_work_is_spread(self):
        for h2e, most in ((True, 100), (False, 160)):
            ap = self.point(h2e=h2e)
            for _ in range(100):
                if self.bridge.state() == SAE_STATE:
                    break
                if self.bridge.channel == t.CHANNEL:
                    ap.give(ap.beacon())
                self.bridge.tick(130)
            ticks = 0
            while not (sent := t.frames(self.bridge.tick(1))):
                ticks += 1
            ap.begin(sent[0])
            ap.give(ap.answer)
            while not t.frames(self.bridge.tick(1)):
                ticks += 1
            self.assertGreater(ticks, 40)
            self.assertLess(ticks, most)

    def test_wpa2_network_is_unchanged(self):
        self.bridge.connect(t.SSID, t.PASS)
        ap = t.AccessPoint(self.bridge)
        ap.associate()
        self.assertEqual(t.events(ap.handshake()), [(t.CONNECTED, 0)])
        # Without protection a deauthentication in the clear is obeyed,
        # and the station comes back by itself.
        out = self.bridge.receive(t.mgmt(DEAUTH, b"\3\0"))
        self.assertEqual(t.events(out), [(t.DISCONNECTED, 3)])
        self.assertEqual(self.bridge.state(), t.WAITING)
        # A network that has become WPA3 needs the password, which is gone.
        with self.assertRaises(AssertionError):
            Wpa3Point(self.bridge).scan()

    def test_wpa2_twin(self):
        """A stronger copy of the network with PSK only gets nothing."""
        twin = bytes.fromhex("02deadbeef01")
        for h2e in (True, False):
            for first in (True, False):
                ap = self.point(h2e=h2e, bssid=t.AP)
                copy = (t.beacon(bssid=twin), -10)
                if not first:
                    ap.beacon, real = (lambda: copy[0]), ap.beacon()
                    copy = (real, -90)
                sent = ap.scan(copy)
                self.assertEqual(sent[4:10], t.AP)
                self.assertEqual(sent[24], 3)
                self.bridge.call("D")

    def test_open_join_refuses(self):
        ap = Wpa3Point(self.bridge)
        self.bridge.connect(t.SSID, "")
        with self.assertRaises(AssertionError):
            ap.scan()
        self.assertEqual(self.bridge.state(), t.IDLE)

    def test_unsupported(self):
        bad = bytearray(WPA3)
        bad[-1] = 12  # BIP-GMAC-256
        for element, problem in ((bytes(bad), 2), (rsn([8], 0), 2), (rsn([2], 0xC0), 16)):
            self.bridge.connect(t.SSID, t.PASS)
            out = []
            for _ in range(20):
                if self.bridge.channel == t.CHANNEL:
                    self.bridge.receive(t.beacon(element))
                out += self.bridge.tick(130)
            self.assertEqual(len(t.events(out)), 1)
            self.assertEqual(t.events(out)[0][0], t.UNSUPPORTED)
            self.assertTrue(t.events(out)[0][1] & problem)
            self.assertEqual(t.frames(out), [])


class Handshake(Wpa3Test):
    def test_token(self):
        for h2e in (True, False):
            ap = self.point(h2e=h2e)
            first = ap.commit_of(ap.scan())
            token = bytes(range(32))

            def ask(value, group=b"\x13\0"):
                if h2e:
                    value = bytes([255, len(value) + 1, 93]) + value
                return ap.auth(1, w.STATUS_TOKEN, group + value)

            self.assertIgnored(ap, ask(b""), ask(token, b"\x14\0"), ap.auth(1, w.STATUS_TOKEN))
            if h2e:
                self.assertIgnored(ap, ap.auth(1, 76, b"\x13\0" + token),
                                   ap.auth(1, 76, b"\x13\0\xff\x21\x5d" + token[:-1]),
                                   ap.auth(1, 76, b"\x13\0\xff\0\x5d" + token))
            for i in range(3):
                sent = t.frames(ap.give(ask(token[i:])))
                self.assertEqual(ap.commit_of(sent[0], token[i:]), first)
            # It does not go on for ever.
            self.assertIgnored(ap, ask(token))
            # A commit that is sent again takes the token along.
            again = t.frames(self.bridge.tick(1000))[0]
            self.assertEqual(ap.commit_of(again, token[2:]), first)
            plain = again[:32] + first
            ap.begin(plain)
            ap.give(ap.answer)
            self.assertTrue(ap.sae.genuine(ap.confirm_of(ap.compute(), 1)))
            ap.pmk = ap.sae.pmk
            ap.accept(t.frames(ap.give(ap.auth(2, 0, ap.sae.confirm()))))
            self.assertIsNotNone(ap.handshake())

    def test_commits_that_prove_nothing(self):
        for h2e in (True, False):
            ap = self.point(h2e=h2e)
            sent = ap.scan()
            ap.begin(sent)
            own, good, ok = ap.commit_of(sent), ap.sae.commit, ap.status
            off = good[:95] + bytes([good[95] ^ 1])
            n = w.N.to_bytes(32, "big")
            bodies = [own, own[:32] + good[32:], good[:32] + own[32:], off, good[:95], b"",
                      bytes(32) + good[32:], bytes(31) + b"\1" + good[32:], n + good[32:],
                      b"\xff" * 32 + good[32:], good[:32] + bytes(64), good[:32] + b"\xff" * 64]
            self.assertIgnored(ap, *(ap.auth(1, ok, b"\x13\0" + b) for b in bodies))
            self.assertIgnored(ap, sent, ap.auth(1, ok), ap.auth(1, ok, b"\x14\0" + good),
                               ap.auth(1, 0 if h2e else 126, b"\x13\0" + good),
                               ap.auth(2, 0, bytes(34)), ap.auth(3, 0, b"\x13\0" + good),
                               t.mgmt(AUTH, b"\0\0\2\0\0\0"),
                               t.mgmt(AUTH, ap.answer[24:], sa=t.PEER))
            if h2e:  # a list of rejected groups, though we asked for only one
                self.assertIgnored(ap, ap.auth(1, ok, b"\x13\0" + good + b"\xff\3\x5c\x14\0"))
            for _ in range(150):  # nor is it working on any of them
                self.assertEqual(self.bridge.tick(1), [])
            # None of it cost us the exchange.
            self.assertIgnored(ap, ap.answer)
            self.assertTrue(ap.sae.genuine(ap.confirm_of(ap.compute(), 1)))
            # A second, other commit changes nothing now, nor do bad confirms.
            other = w.Sae(ap.password, t.SSID, t.AP, t.STA, h2e, (77, 88))
            right = ap.sae.confirm()
            self.assertIgnored(ap, ap.auth(1, ok, b"\x13\0" + other.commit),
                               ap.auth(2, 0, right[:33]), ap.auth(2, 0, bytes(34)),
                               ap.auth(2, 0, b"\2" + right[1:]),
                               ap.auth(2, 0, right[:33] + bytes([right[33] ^ 1])))
            ap.pmk = ap.sae.pmk
            ap.accept(t.frames(ap.give(ap.auth(2, 0, right))))
            self.bridge.call("D")

    def test_replayed_exchange(self):
        """Old frames of the real access point do not make a connection."""
        ap = self.point()
        ap.sae_exchange()
        old = ap.sae
        old_confirm = ap.auth(2, 0, b"\1\0" + w.sha256(old.kck, b"\1\0", old.commit,
                                                                old.peer))
        self.bridge.connect(t.SSID, t.PASS)
        sent = ap.scan()
        self.assertNotEqual(ap.commit_of(sent), old.peer)
        self.assertIgnored(ap, ap.answer)
        confirm = ap.confirm_of(ap.compute(), 1)
        self.assertFalse(old.genuine(confirm))
        self.assertIgnored(ap, old_confirm)
        self.assertEqual(self.bridge.state(), SAE_STATE)

    def test_own_confirm_reflected(self):
        ap = self.point()
        ap.begin(ap.scan())
        ap.give(ap.answer)
        self.assertIgnored(ap, ap.auth(2, 0, ap.confirm_of(ap.compute(), 1)))

    def test_lost_frames(self):
        ap = self.point()
        first = ap.scan()
        # Our commit is lost twice: the same one again, after a second.
        for _ in range(2):
            self.assertEqual(self.bridge.tick(999), [])
            again = t.frames(self.bridge.tick(1))[0]
            self.assertEqual(again[24:], first[24:])
        ap.begin(again)
        ap.give(ap.answer)
        # Our confirm is lost: a new one with the next number.
        self.assertTrue(ap.sae.genuine(ap.confirm_of(ap.compute(), 1)))
        self.assertEqual(self.bridge.tick(999), [])
        self.assertTrue(ap.sae.genuine(ap.confirm_of(t.frames(self.bridge.tick(1))[0], 2)))
        # It has not come either, and the access point sends its commit again.
        self.assertTrue(ap.sae.genuine(ap.confirm_of(t.frames(ap.give(ap.answer))[0], 3)))
        # That is bounded.
        self.assertIgnored(ap, ap.answer)
        # Its first confirm was lost, the second arrives.
        ap.sae.confirm()
        ap.pmk = ap.sae.pmk
        ap.accept(t.frames(ap.give(ap.auth(2, 0, ap.sae.confirm()))))
        self.assertIsNotNone(ap.handshake())

    def failures(self, ap, answer, most=20):
        """Attempts, each ended by answer(commit). The events and everything sent."""
        out = []
        for attempts in range(1, most):
            try:
                first = ap.scan()
            except AssertionError:
                return attempts - 1, out
            out.append(first)
            events = answer(first)
            if events:
                return attempts, events
        raise AssertionError("no end")

    def wrong(self, ap, say):
        """An access point with another password refuses our confirm."""
        def answer(first):
            ap.begin(first)
            ap.give(ap.answer)
            self.assertFalse(ap.sae.genuine(ap.confirm_of(ap.compute(), 1)))
            events = []
            for f in say:
                events += t.events(ap.give(f) if f else self.bridge.tick(1000))
            return events
        return answer

    def test_wrong_password(self):
        challenge = t.mgmt(AUTH, b"\3\0\2\0\x0f\0")
        for element in (WPA3, TRANSITION):
            for h2e in (True, False):
                # Refused with a status, or with silence while it still beacons.
                beacon = Wpa3Point(self.bridge, element=element, h2e=h2e).beacon()
                for say in ([challenge], [None, beacon, None, None]):
                    ap = self.point("not the password", element=element, h2e=h2e)
                    tries, events = self.failures(ap, self.wrong(ap, say))
                    self.assertEqual((tries, events), (2, [(t.WRONG_PASSWORD, 0)]))
                    self.assertEqual(self.bridge.state(), t.IDLE)

    def test_silence_is_no_wrong_password(self):
        """Gone in the middle, never answered, or refused for another reason."""
        gone = [None] * 3
        cases = [("not the password", gone), (None, gone),
                 ("not the password", [t.mgmt(AUTH, b"\3\0\2\0\1\0")]),
                 (None, [t.mgmt(AUTH, b"\3\0\1\0\1\0")])]
        for password, say in cases:
            ap = self.point(password or t.PASS)
            def silent(first):
                events = []
                for f in say:
                    events += t.events(ap.give(f) if f else self.bridge.tick(1000))
                return events
            answer = self.wrong(ap, say) if password else silent
            tries, events = self.failures(ap, answer)
            self.assertEqual((tries, events), (6, [(t.FAILED, SAE_STATE)]))

    def test_group_refused(self):
        for element in (WPA3, TRANSITION):
            for refusal in (b"\3\0\1\0\x4d\0\x13\0", b"\3\0\1\0\x0d\0"):
                ap = self.point(element=element)
                tries, events = self.failures(
                    ap, lambda _: t.events(ap.give(t.mgmt(AUTH, refusal))))
                self.assertEqual((tries, events), (6, [(t.UNSUPPORTED, 2)]))

    def test_never_falls_back(self):
        """On a transition network every frame to it is SAE, however it fails."""
        ap = self.point("not the password", element=TRANSITION)
        sent = []
        real = self.bridge.call
        def call(kind, payload=b""):
            out = real(kind, payload)
            sent.extend(t.frames(out))
            return out
        self.bridge.call = call
        self.failures(ap, lambda _: t.events(ap.give(t.mgmt(AUTH, b"\3\0\1\0\1\0"))))
        self.assertEqual(len(sent), 6)
        self.assertEqual({f[24] for f in sent if f[0] == AUTH}, {3})

    def test_four_way_failure_is_no_wrong_password(self):
        ap = self.point()
        def answer(first):
            ap.begin(first)
            ap.give(ap.answer)
            ap.compute()
            ap.pmk = ap.sae.pmk
            ap.accept(t.frames(ap.give(ap.auth(2, 0, ap.sae.confirm()))))
            self.assertEqual(len(ap.message1()), 1)
            return t.events(self.bridge.tick(2000))
        tries, events = self.failures(ap, answer)
        self.assertEqual((tries, events), (6, [(t.FAILED, t.HANDSHAKE)]))

    def test_key_messages(self):
        ap = self.point()
        ap.associate()
        # The descriptor version of WPA2 has no place here.
        self.assertEqual(ap.message1(version=2), [])
        ap.message2()
        # No IGTK, a bad MIC, a truncated IGTK or a wrong key ID.
        group = t.gtk_kde(1, ap.gtk)
        base = ap.element + ap.rsnx + group
        kde = igtk_kde(4, 0, ap.igtk)
        for data in (base, base + kde + kde, base + bytes([0xDD, 27]) + kde[2:-1],
                     base + igtk_kde(3, 0, ap.igtk), ap.element + ap.rsnx + kde):
            self.assertEqual(ap.message3(data), [])
        self.assertEqual(ap.message3(kck=bytes(16)), [])
        self.assertEqual(ap.message3(version=2), [])
        # A beacon with the sign of hash-to-element taken out, or changed.
        for data in (ap.element + group + kde, ap.element + b"\xf4\1\0" + group + kde,
                     rsn([8], 0x80) + ap.rsnx + group + kde):
            with self.subTest(data=data.hex()):
                ap = self.point()
                ap.associate()
                ap.message2()
                out = ap.message3(data)
                self.assertEqual([f[0] for f in t.frames(out)], [DEAUTH])
                self.assertEqual(t.frames(out)[0][24:], b"\x11\0")
                self.assertNotIn("K", [k for k, _ in out])

    def test_hidden_h2e(self):
        """RSNXE was stripped from the beacon: message 3 brings it to light."""
        ap = self.point(h2e=False)
        ap.associate()
        ap.message2()
        out = ap.message3(ap.element + RSNX + t.gtk_kde(1, ap.gtk) + igtk_kde(4, 0, ap.igtk))
        self.assertEqual([f[0] for f in t.frames(out)], [DEAUTH])
        self.assertNotIn("K", [k for k, _ in out])


class Protection(Wpa3Test):
    def query(self, out):
        sent = t.frames(out)
        self.assertEqual(len(sent), 1)
        self.assertEqual(sent[0][0], ACTION)
        return reveal(self.ap.tk, sent[0])

    def setUp(self):
        super().setUp()
        self.ap = self.online()

    def assertConnected(self):
        self.assertEqual(self.bridge.state(), t.CONNECTED_STATE)

    def assertLost(self, out, reason):
        self.assertEqual(t.events(out), [(t.DISCONNECTED, reason)])
        self.assertIn(("K", bytes([1, 0])), out)
        self.assertEqual(self.bridge.state(), t.IDLE)

    def test_forged_deauth(self):
        ap = self.ap
        for kind in (DEAUTH, DISASSOC):
            for reason in (1, 2, 3, 8, 15):
                self.assertIgnored(ap, ap.mgmt(kind, bytes([reason, 0])),
                                   ap.mgmt(kind, bytes([reason, 0]), da=EVERYONE))
            self.assertIgnored(ap, ap.mgmt(kind, b"\7\0", da=EVERYONE))
            # Marked as decrypted, though no key is in the hardware.
            self.assertIgnored(ap, ap.mgmt(kind, b"\3\0"), decrypted=True)
        self.assertIgnored(ap, ap.mgmt(AUTH, b"\3\0\1\0\0\0"), ap.mgmt(0x10, bytes(6)))
        self.assertConnected()

    def test_genuine_deauth(self):
        ap = self.ap
        frame = ap.secret_mgmt(DEAUTH, b"\3\0")
        bad = frame[:-1] + bytes([frame[-1] ^ 1])
        self.assertIgnored(ap, bad, protect(bytes(16), 9, ap.mgmt(DEAUTH, b"\3\0")))
        # The kind of frame and the flag in the nonce are covered too.
        self.assertIgnored(ap, bytes([DISASSOC]) + frame[1:])
        self.assertLost(ap.give(frame), 3)

    def test_replayed_management(self):
        ap = self.ap
        ask = ap.secret_mgmt(ACTION, b"\x08\0\x34\x12")
        self.assertEqual(self.query(ap.give(ask)), b"\x08\1\x34\x12")
        self.assertIgnored(ap, ask)
        # Its counter is its own: data with the same number is still new.
        self.assertEqual(len(ap.give(ap.data_frame(b"\x08\0" + bytes(20), ap.tk))), 1)
        self.assertEqual(self.query(ap.give(ap.secret_mgmt(ACTION, b"\x08\0\x35\x12"))),
                         b"\x08\1\x35\x12")

    def test_answers_only_protected_queries(self):
        ap = self.ap
        self.assertIgnored(ap, ap.mgmt(ACTION, b"\x08\0\1\0"),
                           ap.mgmt(ACTION, b"\x08\0\1\0", da=EVERYONE),
                           ap.broadcast(ACTION, b"\x08\0\1\0", 3),
                           ap.secret_mgmt(ACTION, b"\x08\0\1"), ap.secret_mgmt(ACTION, b"\x07\0\1\0"),
                           ap.secret_mgmt(ACTION, b"\x08\2\1\0"))

    def test_query_answered(self):
        ap = self.ap
        for reason in (6, 7):
            first = self.query(ap.give(ap.mgmt(DEAUTH, bytes([reason, 0]))))
            self.assertEqual(first[:2], b"\x08\0")
            number = struct.unpack("<H", first[2:])[0]
            # More of them do not make more queries.
            self.assertIgnored(ap, ap.mgmt(DEAUTH, b"\7\0"), ap.mgmt(DISASSOC, b"\6\0"))
            self.assertEqual(self.bridge.tick(200), [])
            second = self.query(self.bridge.tick(1))
            self.assertEqual(second, b"\x08\0" + struct.pack("<H", (number + 1) & 0xFFFF))
            # Answers that are not protected, or not to our question.
            answer = b"\x08\1" + first[2:]
            wrong = b"\x08\1" + struct.pack("<H", (number + 2) & 0xFFFF)
            self.assertIgnored(ap, ap.mgmt(ACTION, answer), ap.secret_mgmt(ACTION, wrong),
                               ap.broadcast(ACTION, answer, 7 + reason))
            self.assertEqual(len(t.frames(self.bridge.tick(201))), 1)
            self.assertIgnored(ap, ap.secret_mgmt(ACTION, answer))
            for _ in range(8):
                self.assertEqual(self.bridge.tick(300), [])
            self.assertConnected()

    def test_query_unanswered(self):
        """The access point has restarted and knows no key."""
        ap = self.ap
        self.query(ap.give(ap.mgmt(DEAUTH, b"\7\0")))
        asked, out = 1, []
        for _ in range(14):
            out = self.bridge.tick(67)
            self.assertEqual(t.events(out), [])
            asked += len(t.frames(out))
        self.assertEqual(asked, 5)
        self.assertLost(self.bridge.tick(100), 0)

    def test_broadcast(self):
        ap = self.ap
        body = b"\3\0"
        good = ap.broadcast(DEAUTH, body, 1)
        self.assertIgnored(ap, ap.broadcast(DEAUTH, body, 0),  # the number in message 3
                           ap.broadcast(DEAUTH, body, 1, key=bytes(16)),
                           ap.broadcast(DEAUTH, body, 1, key=ap.gtk),
                           ap.broadcast(DEAUTH, body, 1, key_id=5),
                           good[:24] + b"\4" + good[25:], good[:-1] + bytes([good[-1] ^ 1]),
                           bytes([DISASSOC]) + good[1:])
        self.assertConnected()
        self.assertLost(ap.give(good), 3)

    def test_broadcast_replay(self):
        ap = self.ap
        # A frame we have no use for still moves the packet number.
        self.assertIgnored(ap, ap.broadcast(ACTION, b"\x04\0", 10))
        self.assertIgnored(ap, ap.broadcast(DEAUTH, b"\3\0", 9), ap.broadcast(DEAUTH, b"\3\0", 10))
        # The same IGTK with an older number, in a group rekey and in a
        # repeated message 3, opens nothing for the past.
        ap.gtk = bytes(range(0x50, 0x60))
        out, answers = ap.group(t.gtk_kde(1, ap.gtk) + igtk_kde(4, 0, ap.igtk))
        self.assertEqual(answers, 1)
        self.assertIgnored(ap, ap.broadcast(DEAUTH, b"\3\0", 9))
        self.assertEqual(len(ap.sent_eapol(ap.message3())), 1)
        self.assertIgnored(ap, ap.broadcast(DEAUTH, b"\3\0", 9))
        self.assertConnected()
        self.assertLost(ap.give(ap.broadcast(DEAUTH, b"\3\0", 11)), 3)

    def test_new_igtk(self):
        ap = self.ap
        old, ap.igtk, ap.igtk_id = ap.igtk, bytes(range(0xE0, 0xF0)), 5
        ap.gtk_id, ap.gtk = 2, bytes(range(0x50, 0x60))
        out, answers = ap.group(t.gtk_kde(2, ap.gtk) + igtk_kde(5, 40, ap.igtk))
        self.assertEqual(answers, 1)
        self.assertIn(("K", bytes([0, 2]) + ap.gtk), out)
        self.assertIgnored(ap, ap.broadcast(DEAUTH, b"\3\0", 90, key=old, key_id=4),
                           ap.broadcast(DEAUTH, b"\3\0", 40))
        # Without an IGTK the one in use stays.
        ap.gtk_id, ap.gtk = 1, bytes(range(0x60, 0x70))
        self.assertEqual(ap.group(t.gtk_kde(1, ap.gtk))[1], 1)
        self.assertLost(ap.give(ap.broadcast(DEAUTH, b"\3\0", 41)), 3)

    def test_pairwise_rekey(self):
        ap = self.ap
        ap.anonce = bytes(range(0x10, 0x30))
        m1 = ap.key(t.PAIRWISE | t.ACK, nonce=ap.anonce)
        m2 = ap.sent_eapol(ap.give(ap.eapol(m1, encrypted=True)), encrypted=True)
        ap.derive(m2[0]["nonce"])
        self.assertEqual(mic(ap.ptk[:16], m2[0]["raw"]), m2[0]["mic"])
        out = ap.message3(encrypted=True)
        self.assertEqual(len(ap.sent_eapol(out, encrypted=True)), 1)
        ap.tk, ap.pn = ap.ptk[32:], 0
        self.assertEqual([d for k, d in out if k == "K"], [bytes([1, 0]) + ap.tk])
        ap.mgmt_pn = 0
        self.assertEqual(self.query(ap.give(ap.secret_mgmt(ACTION, b"\x08\0\1\0"))), b"\x08\1\1\0")

    def test_rekey_mismatch_leaves(self):
        """A message 3 that denies the beacon, while connected: over for good."""
        ap = self.ap
        ap.anonce = bytes(range(0x10, 0x30))
        m2 = ap.sent_eapol(ap.give(ap.eapol(ap.key(t.PAIRWISE | t.ACK, nonce=ap.anonce),
                                            encrypted=True)), encrypted=True)
        ap.derive(m2[0]["nonce"])
        data = ap.element + t.gtk_kde(1, ap.gtk) + igtk_kde(4, 0, ap.igtk)
        out = ap.message3(data, encrypted=True)
        self.assertEqual(reveal(ap.tk, t.frames(out)[0]), b"\x11\0")
        self.assertLost(out, 0)

    def test_goodbye_is_protected(self):
        out = self.bridge.call("D")
        sent = t.frames(out)
        self.assertEqual((len(sent), sent[0][0]), (1, DEAUTH))
        self.assertEqual(reveal(self.ap.tk, sent[0]), b"\3\0")
        self.assertEqual(self.bridge.state(), t.IDLE)

    def test_beacon_loss(self):
        self.assertLost(self.bridge.tick(10001), 0)

    def test_hardware_keys(self):
        self.bridge.close()
        self.bridge = t.Bridge(offload=True)
        ap = self.ap = self.online()
        self.assertIgnored(ap, ap.mgmt(DEAUTH, b"\3\0"), ap.mgmt(ACTION, b"\x08\0\1\0"),
                           ap.mgmt(DEAUTH, b"\3\0", da=EVERYONE))
        # The group key says nothing about management frames.
        self.assertIgnored(ap, ap.mgmt(DEAUTH, b"\3\0", da=EVERYONE), decrypted=True)
        out = ap.give(ap.mgmt(ACTION, b"\x08\0\1\0"), decrypted=True)
        self.assertEqual(t.frames(out), [])
        self.assertEqual([f[24:] for f in t.hardware_frames(out)], [b"\x08\1\1\0"])
        self.assertLost(ap.give(ap.mgmt(DEAUTH, b"\3\0"), decrypted=True), 3)
        self.online()
        out = self.bridge.call("D")
        self.assertEqual([f[24:] for f in t.hardware_frames(out)], [b"\3\0"])


class Arithmetic(unittest.TestCase):
    """The access point's own arithmetic against published values."""

    def test_curve(self):
        self.assertEqual(w.times(w.N, w.G), None)
        self.assertEqual(w.times(w.N - 1, w.G), (w.G[0], w.P - w.G[1]))

    def test_map(self):
        # RFC 9380 J.1.1, the empty message: u[0] and Q0.
        x, y = w.sswu(0xAD5342C66A6DD0FF080DF1DA0EA1C04B96E0330DD89406465EEBA11582515009)
        self.assertEqual(x, 0xAB640A12220D3FF283510FF3F4B1953D09FAD35795140B1C5D64F313967934D5)
        self.assertEqual(y, 0xDCCB558863804A881D4FFF3455716C836CEF230E5209594DDD33D85C565B19B1)

    def test_cmac(self):
        aes = t.AES128(bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c"))
        text = bytes.fromhex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                             "30c81c46a35ce411")
        for size, want in ((0, "bb1d6929e95937287fa37d129b756746"),
                           (16, "070a16b46b4d4144f79bdd9dd04a287c"),
                           (40, "dfa66747de9ae63030ca32611497c827")):
            self.assertEqual(w.cmac(aes, text[:size]).hex(), want)


if __name__ == "__main__":
    unittest.main(verbosity=0)
