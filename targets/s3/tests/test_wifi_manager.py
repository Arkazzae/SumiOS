"""The Wi-Fi manager against simulated access points, on virtual time.

The 802.11 side is test_wifi.py's: its own AES, CCM, key wrap and PRF. This
file adds access points that come and go, and DHCP, DNS and SNTP servers
written from RFCs 2131, 1035 and 4330. TCP behind them is a second native
stack inside the bridge. Nothing here opens a network or device.
"""
import functools
import struct
import unittest

import test_wifi as t
import test_wifi_wpa3 as t3
import wifi_wpa3 as w

OFF, SEARCHING, CONNECTING, ONLINE, FAILED = range(5)
OUT_OF_REACH, WRONG_PASSWORD, NO_ADDRESS, NO_MEMORY, NOT_ALLOWED, FULL, NOT_STARTED = range(7)
SCAN, JOIN, STOP, FORGET, WIFI, SYNC = range(6)
PENDING, OFFLINE, FAILED_REQUEST = -1, -3, -5  # sumios/connect.h
WORDS = "open", "wep", "wpa", "wpa2", "wpa3", "other"
WPA1 = bytes([0xDD, 22, 0, 0x50, 0xF2, 1, 1, 0, 0, 0x50, 0xF2, 2, 1, 0, 0, 0x50, 0xF2, 2, 1, 0, 0, 0x50, 0xF2, 2])
ROUTER, CLIENT = bytes([10, 0, 0, 1]), bytes([10, 0, 0, 50])
MASK = bytes([255, 255, 255, 0])
ROUTER_MAC = bytes([2, 1, 2, 3, 4, 5])
NOW = 1_798_000_000  # December 2026, what the time server says
HOUR, DAY = 3_600_000, 86_400_000
PASS = "correct horse"

pmk = functools.lru_cache(None)(t.pmk)
t.AES128 = functools.lru_cache(64)(t.AES128)  # one key schedule for each key
MIXED_OFF = b""


def checksum(data):
    data += bytes(len(data) % 2)
    total = sum(struct.unpack(f">{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


def udp(source, port, destination, to, data, mac=t.STA):
    body = struct.pack(">HHHH", port, to, 8 + len(data), 0) + data
    head = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(body), 1, 0, 64, 17, 0, source, destination)
    head = head[:10] + struct.pack(">H", checksum(head)) + head[12:]
    return mac + ROUTER_MAC + b"\x08\x00" + head + body


class AP:
    """One access point. `silent` never answers, `rsn` is its RSN element."""

    def __init__(self, name, password=PASS, channel=6, number=1, rssi=-50, rsn=None, hidden=False,
                 silent=False, country=None):
        self.name, self.channel, self.rssi = name.encode(), channel, rssi
        self.bssid = bytes([2, 0x11, 0x22, 0x33, 0x44, number])
        self.hidden, self.silent, self.country = hidden, silent, country
        self.password = password
        self.rsn = (t.RSN_WPA2 if password else b"") if rsn is None else rsn
        self.associations = 0
        self.reset()

    def reset(self):
        self.tk = self.waiting = None
        self.up = False
        self.replay = self.pn = 0

    def beacon(self, hidden):
        name = b"" if hidden else self.name
        extra = b"" if not self.country else b"\x07\x06" + self.country.encode() + b" \x01\x0d\x14"
        return t.beacon(self.rsn + extra, name, self.channel, self.bssid, bool(self.password))

    def mgmt(self, kind, body):
        return t.mgmt(kind, body, sa=self.bssid, bssid=self.bssid)

    def data(self, payload, sa, encrypt):
        header = bytes([8, 2]) + b"\0\0" + t.STA + self.bssid + sa + b"\0\0"
        if not encrypt:
            return header + payload
        self.pn += 1
        return t.ccmp_encrypt(self.tk, header, payload, self.pn)

    def eapol(self, frame):
        return self.data(t.SNAP + b"\x88\x8e" + frame, self.bssid, False)

    def message1(self):
        self.replay += 1
        return self.eapol(t.eapol_key(t.INFO_V2 | t.PAIRWISE | t.ACK, self.replay, bytes(range(32))))

    def heard(self, frame):
        """Answers to a frame of the station."""
        kind = frame[0]
        if self.silent or kind == 0x40:
            if kind == 0x40 and not self.silent:
                name = t.elements(frame[24:])[0]
                if name == self.name or not name:
                    return [bytes([0x50]) + self.beacon(self.hidden and not name)[1:]]
            return []
        if frame[4:10] != self.bssid:
            return []
        if kind == 0xB0:
            self.reset()
            return [self.mgmt(0xB0, b"\0\0\2\0\0\0")]
        if kind == 0x00:
            assert t.elements(frame[28:])[0] == self.name
            self.associations += 1
            out = [self.mgmt(0x10, struct.pack("<HHH", 0x11, 0, 0xC001))]
            if self.password:
                return out + [self.message1()]
            self.up = True
            return out
        if kind == 0xC0:
            self.reset()
            return []
        if not self.password:
            body = frame[24:]
        elif frame[1] & 0x40:
            if not self.tk:
                return []
            body = t.ccmp_decrypt(self.tk, frame)[2]
            assert body is not None, "a frame under another key"
        else:
            body = frame[24:]
        if body[6:8] == b"\x88\x8e":
            return self.key(t.parse_key(body[8:]))
        if self.up:
            assert not self.password or frame[1] & 0x40, "data in the clear"
            self.air.ethernet(self, frame[16:22] + frame[10:16] + body[6:])
        return []

    def key(self, m):
        if m["info"] & t.SECURE:
            if self.waiting and t.mic_ok(self.waiting[:16], m["raw"]):
                self.tk, self.up, self.waiting = self.waiting[32:48], True, None
            return []
        k = t.ptk(pmk(self.password, self.name), self.bssid, t.STA, bytes(range(32)), m["nonce"])
        if not t.mic_ok(k[:16], m["raw"]):
            return []  # a wrong password: say nothing, as real ones do
        self.waiting = k
        self.replay += 1
        data = t.key_wrap(k[16:32], t.pad_key_data(self.rsn + t.gtk_kde(1, bytes(range(0x30, 0x40)))))
        return [self.eapol(t.eapol_key(t.INFO_V2 | t.PAIRWISE | t.INSTALL | t.ACK | t.MIC | t.SECURE
                                       | t.ENCRYPTED, self.replay, bytes(range(32)), data, kck=k[:16]))]


class SafeAP(AP):
    """One with SAE and management frame protection. With `mixed`, PSK is on
    offer too. `broken` answers every commit with this status."""

    def __init__(self, name, mixed=False, broken=0, **k):
        super().__init__(name, rsn=(t3.TRANSITION if mixed else t3.WPA3) + t3.RSNX, **k)
        self.broken, self.algorithms = broken, []

    def heard(self, frame):
        kind = frame[0]
        if self.silent or frame[4:10] != self.bssid or kind == 0x40:
            return super().heard(frame)
        if kind == 0xB0:
            self.algorithms.append(frame[24])
            if frame[24] == 0:
                self.sae = None
                return super().heard(frame)
            if self.broken:
                return [self.mgmt(0xB0, struct.pack("<HHH", 3, 1, self.broken))]
            if frame[26] == 1:
                self.reset()
                self.sae = w.Sae(self.password, self.name, self.bssid, t.STA, True)
                self.sae.process(frame[32:])
                return [self.mgmt(0xB0, struct.pack("<HHHH", 3, 1, 126, 19) + self.sae.commit)]
            if not self.sae.genuine(frame[30:]):
                return [self.mgmt(0xB0, struct.pack("<HHH", 3, 2, 15))]
            return [self.mgmt(0xB0, struct.pack("<HHH", 3, 2, 0) + self.sae.confirm())]
        if kind == 0xD0:
            return []
        return super().heard(frame)

    def sealed(self, info, nonce=bytes(32), data=b"", kck=None):
        self.replay += 1
        frame = t.eapol_key(info, self.replay, nonce, data)
        return self.eapol(frame[:81] + t3.mic(kck, frame) + frame[97:] if kck else frame)

    def message1(self):
        if not self.sae:
            return super().message1()
        return self.sealed(t.PAIRWISE | t.ACK, bytes(range(32)))

    def key(self, m):
        if not self.sae:
            return super().key(m)
        if m["info"] & t.SECURE:
            if self.waiting and t3.mic(self.waiting[:16], m["raw"]) == m["mic"]:
                self.tk, self.up, self.waiting = self.waiting[32:48], True, None
            return []
        nonce = bytes(range(32))
        k = w.kdf(self.sae.pmk, b"Pairwise key expansion",
                  min(self.bssid, t.STA) + max(self.bssid, t.STA) + min(nonce, m["nonce"])
                  + max(nonce, m["nonce"]), 48)
        assert t3.mic(k[:16], m["raw"]) == m["mic"]
        self.waiting = k
        data = self.rsn + t.gtk_kde(1, bytes(range(0x30, 0x40))) + t3.igtk_kde(4, 0, bytes(16))
        return [self.sealed(t.PAIRWISE | t.INSTALL | t.ACK | t.MIC | t.SECURE | t.ENCRYPTED, nonce,
                            t.key_wrap(k[16:32], t.pad_key_data(data)), k[:16])]


class Air(t.Bridge):
    def __init__(self, *aps, lend=True, stored=None, before=()):
        self.aps = list(aps)
        self.radio, self.ms, self.powered = False, 0, 0
        self.log, self.sent, self.requests, self.service = [], [], [], []
        self.dhcp = self.dns = self.ntp = True
        self.leases = self.lookups = self.times = 0
        self.goodbyes = self.probes = self.refused = self.unsaved = 0
        self.proc = t.subprocess.Popen([str(t.BRIDGE)], stdin=t.subprocess.PIPE,
                                       stdout=t.subprocess.PIPE)
        self.channel = 0
        if stored is not None:
            self.call("K", stored)
        for name, value in before:
            self.value(name, value)
        self.call("I", t.STA)
        if lend:
            self.lend()

    # Commands.
    def ask(self, what, name="", password="", on=False):
        name = name if isinstance(name, bytes) else name.encode()
        out = self.call("A", bytes([what, on, len(name)]) + name + password.encode())
        self.take(out)
        return dict(out)["B"] == b"\1"

    def lend(self, enough=True):
        self.call("l", bytes([enough]))

    def recall(self):
        self.take(self.call("r"))

    def hold(self, on=True):
        self.call("+" if on else "-")

    def value(self, name, value=b"", space="!radio"):
        return dict(self.call("k", bytes([len(space)]) + space.encode() + bytes([len(name)])
                              + name.encode() + value))["K"]

    # The Portal.
    def remember(self, name, password=""):
        name = name.encode()
        out = self.call("N", bytes([len(name)]) + name + password.encode())
        self.take(out)
        return dict(out)["B"][0]

    def forget(self, name):
        out = self.call("F", name.encode())
        self.take(out)
        return dict(out)["B"][0]

    def listed(self):
        return [(d[1:].decode(), bool(d[0])) for kind, d in self.call("L") if kind == "L"]

    def fill(self):
        """The store takes no more."""
        for i in range(20):
            for size in (1000, 100, 10):
                self.call("k", b"\4fill\3" + b"%c%02d" % (97 + size % 7, i) + bytes([i + 1]) * size)

    def known(self):
        out = dict(self.call("K"))
        count, canonical, whole = out["k"]
        assert canonical and whole, "not what the release would have stored"
        blob = out["K"]
        assert blob[0] == 1 and blob[1] == count
        found = []
        for i in range(count):
            n = blob[2 + 104 * i:106 + 104 * i]
            found.append((n[1:1 + n[0]], n[33:97].rstrip(b"\0").decode(), n[97], n[98:104]))
        return found

    def facts(self):
        f = type("Facts", (), {})()
        f.near, f.known = [], []
        for kind, d in self.call("Q"):
            if kind == "Q":
                (f.state, f.reason, f.connected, f.on, f.known_count, f.near_count) = d[:6]
                f.country = d[6:8].rstrip(b"\0").decode()
                (f.changed, f.refused, f.unsaved, f.bars, f.holds, f.online, f.radio, f.allowed,
                 f.link, f.used, f.cable, f.automatic) = d[8:20]
                self.refused += f.refused
                self.unsaved += f.unsaved
            elif kind == "Y":
                f.synced = struct.unpack("<q", d)[0]
            elif kind == "N":
                f.near.append((d[1:1 + d[0]], d[33], bool(d[34])))
            elif kind == "n":
                f.known.append(d)
        return f

    def networks(self):
        """What the manager tells: searching, searched, joined, near, loudest by channel."""
        n = type("Networks", (), {})()
        n.joined, n.near, n.loudest = None, [], {}
        for kind, d in self.call("V"):
            if kind == "v":
                n.searching, n.searched = map(bool, d)
            elif kind in "JVW":
                one = (d[3:], d[0], struct.unpack("b", d[1:2])[0], WORDS[d[2]])
                if kind == "J":
                    n.joined = one
                elif kind == "V":
                    n.near.append(one)
                else:
                    assert not one[0]
                    n.loudest[one[1]] = one[2:]
        return n

    # Toolkit, through os_request and os_response.
    def request(self, action):
        return struct.unpack("<i", dict(self.call("q", action.encode()))["e"])[0]

    def response(self):
        out = dict(self.call("w"))
        return struct.unpack("<i", out["e"])[0], out["w"]

    def answer(self, ms=25000):
        end = self.ms + ms
        while self.ms < end:
            self.run(20)
            result = self.response()
            if result[0] != PENDING:
                return result
        raise AssertionError("no answer")

    # The world.
    def take(self, out):
        for kind, d in out:
            if kind == "F":
                self.sent.append((self.ms, self.channel, d))
                self.goodbyes += d[0] == 0xC0
                self.probes += d[0] == 0x40
                for ap in list(self.aps):
                    if ap.channel == self.channel:
                        ap.air = self
                        for answer in ap.heard(d):
                            self.give(ap, answer)
            elif kind == "O":
                self.radio = bool(d[0])
                self.powered += self.radio
                self.log.append((self.ms, "radio", self.radio))
            elif kind == "P":
                self.to_station(d)
            elif kind == "G":
                self.requests.append(d)
            elif kind == "S":
                self.service.append(struct.unpack("<3i", d))

    def give(self, ap, frame):
        self.take(self.call("R", struct.pack("<bB", ap.rssi, ap.channel) + frame))

    def to_station(self, ether):
        for ap in self.aps:
            if ap.up and ap.channel == self.channel:
                self.give(ap, ap.data(t.SNAP + ether[12:], ether[6:12], bool(ap.password)))

    def run(self, ms, until=None):
        """Time in steps of 5 ms. Every access point beacons each 100 ms."""
        for _ in range(0, ms, 5):
            self.ms += 5
            self.take(self.call("T", struct.pack("<H", 5)))
            if self.radio:
                for i, ap in enumerate(self.aps):
                    if ap.channel == self.channel and (self.ms + 15 * i) % 100 == 0:
                        self.give(ap, ap.beacon(ap.hidden))
            if until and self.ms % 20 == 0 and until(self.facts()):
                return True
        assert not until, "it never happened"
        return False

    def reach(self, state, ms=20000):
        self.run(ms, lambda f: f.state == state)
        return self.facts()

    def jump(self, ms):
        """Nothing but the clock, for the hours with the radio off."""
        self.ms += ms - ms % 5
        self.take(self.call("j", struct.pack("<I", ms)))

    def turns(self):
        return struct.unpack("<I", dict(self.call("t"))["t"])[0]

    def ethernet(self, ap, frame):
        if frame[12:14] == b"\x08\x00" and frame[23] == 17:
            source, to = struct.unpack(">HH", frame[34:38])
            size = struct.unpack(">H", frame[38:40])[0]
            answer = {67: self.dhcp_server, 53: self.dns_server, 123: self.ntp_server}[to](
                frame[42:34 + size])
            if answer:
                self.to_station(udp(ROUTER, to, CLIENT, source, answer))
            return
        self.take(self.call("E", frame + bytes(max(0, 60 - len(frame)))))

    def dhcp_server(self, m):
        self.leases += 1
        if not self.dhcp:
            return None
        assert m[236:240] == b"\x63\x82\x53\x63" and m[28:34] == t.STA
        options, at = {}, 240
        while m[at] != 255:
            if m[at]:
                options[m[at]] = m[at + 2:at + 2 + m[at + 1]]
                at += 1 + m[at + 1]
            at += 1
        kind = {1: 2, 3: 5}[options[53][0]]
        out = bytes([53, 1, kind, 54, 4]) + ROUTER + bytes([51, 4]) + struct.pack(">I", 86400)
        out += bytes([1, 4]) + MASK + bytes([3, 4]) + ROUTER + bytes([6, 4]) + ROUTER + b"\xff"
        head = bytes([2, 1, 6, 0]) + m[4:8] + bytes(8) + CLIENT + ROUTER + bytes(4) + m[28:44]
        return head + bytes(192) + b"\x63\x82\x53\x63" + out

    def dns_server(self, m):
        self.lookups += 1
        if not self.dns:
            return None
        end = m.index(b"\0", 12) + 5
        return (m[:2] + b"\x81\x80\0\1\0\1\0\0\0\0" + m[12:end] + b"\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4"
                + ROUTER)

    def ntp_server(self, m):
        self.times += 1
        if not self.ntp:
            return None
        seconds = NOW + self.ms // 1000 + 2208988800
        stamp = struct.pack(">II", seconds & 0xFFFFFFFF, 0)
        return bytes([0x24, 1, 0, 0]) + bytes(8) + b"TEST" + stamp + m[40:48] + stamp + stamp


def stored(*networks):
    """The release's blob: format, count and eight records of 104 bytes."""
    out = b""
    for name, password, channel, bssid in networks:
        name = name.encode()
        out += bytes([len(name)]) + name.ljust(32, b"\0") + password.encode().ljust(64, b"\0")
        out += bytes([channel]) + bssid
    return bytes([1, len(networks)]) + out.ljust(832, b"\0")


NOWHERE = (0, bytes(6))
KEPT, BAD, MANY, UNSAVED = range(4)  # s3_wifi_kept_t
HOME = ("Home", PASS) + NOWHERE
QUIET = (("synced", struct.pack("<q", NOW - 10)),)  # with the time known, no daily connection


class ManagerTest(unittest.TestCase):
    PROBES, AWAY = 0, 300  # of a search: probe requests, and ms until it is on another channel
    HIDES = True  # the bridge can hide the rows of Settings

    def air(self, *aps, utc=NOW, **k):
        k.setdefault("before", QUIET)
        air = Air(*aps, **{**k, "lend": False})
        self.addCleanup(air.close)
        if utc:
            air.call("u", struct.pack("<q", utc))
        air.call("I", t.STA)  # started again, with the clock and the store in place
        if k.get("lend", True):
            air.lend()
        return air

    def online(self, air):
        air.hold()
        return air.reach(ONLINE)

    # The whole way.
    def test_service_from_saved_network(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        air.run(500)
        self.assertEqual((air.powered, air.facts().state), (0, OFF))
        air.call("G")
        air.run(20000, lambda f: air.service)
        self.assertEqual(air.service, [(200, 6000, 1)])
        self.assertIn(b"Host: weather.test\r\n", air.requests[0])
        f = air.facts()
        self.assertEqual((f.state, f.connected, f.known, f.bars, f.holds), (ONLINE, 0, [b"Home"], 3, 0))
        # The radio stays on for 30 s, says goodbye and goes off.
        done = air.ms
        air.reach(OFF, 40000)
        self.assertAlmostEqual(air.ms - done, 30000, delta=300)
        self.assertFalse(air.radio)
        self.assertEqual(air.goodbyes, 1)
        f = air.facts()
        self.assertEqual((f.link, f.online, f.connected), (0, 0, 255))
        # Where it was is in the store, so the next time needs no search.
        self.assertEqual(air.known(), [(b"Home", PASS, 6, air.aps[0].bssid)])
        air.sent.clear()
        air.call("G")
        start = air.ms
        air.run(20000, lambda f: len(air.service) == 2)
        self.assertEqual(air.service[1], (200, 6000, 1))
        self.assertLess(air.ms - start, 2000)
        self.assertEqual({c for _, c, _ in air.sent}, {6})

    def test_idle_costs_no_turns(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        air.run(1000)
        air.turns()
        air.run(5000)
        self.assertEqual(air.turns(), 0)
        self.online(air)
        air.turns()
        air.run(5000)
        self.assertLessEqual(air.turns(), 51)

    def test_password_leaves_memory(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        for secret in (PASS.encode(), pmk(PASS, b"Home")):
            seen = dict(air.call("f", secret))["B"][0]
            # The PMK stays with the station, for a new join and in the handshake.
            self.assertEqual(seen, 0 if secret == PASS.encode() else 2)
        air.recall()  # the bridge checks that every byte is zero

    # The clock.
    def test_clock_follows_link(self):
        air = self.air(AP("Home"), stored=stored(HOME), utc=0, before=())
        # Unknown time: the daily connection is due at once.
        air.run(20000, lambda f: f.synced)
        utc = struct.unpack("<q", dict(air.call("U"))["U"])[0]
        self.assertAlmostEqual(utc, NOW + air.ms // 1000, delta=2)
        self.assertEqual(air.value("synced"), struct.pack("<q", air.facts().synced))
        air.reach(OFF, 40000)
        powered = air.powered
        air.jump(DAY - 2 * HOUR)
        air.run(1000)
        self.assertEqual(air.powered, powered)
        # Asleep, a day later: it waits until somebody uses the device.
        air.call("a", b"\0")
        air.jump(2 * HOUR)
        air.run(1000)
        self.assertEqual(air.powered, powered)
        air.call("a", b"\1")
        air.run(20000, lambda f: air.times == 2)
        self.assertEqual(air.powered, powered + 1)

    def test_clock_kept_over_a_restart(self):
        # Right or not, the system has no proof of it until the network says the time.
        air = self.air(AP("Home"), stored=stored(HOME))
        air.run(5000)
        self.assertEqual(air.powered, 0)  # No connection for its sake alone,
        self.online(air)
        air.run(5000, lambda f: air.times == 1)
        self.assertEqual(air.times, 1)  # but with one it asks, once.
        air.run(5000)
        self.assertEqual(air.times, 1)

    def test_daily_attempt_waits_an_hour(self):
        air = self.air(stored=stored(HOME), utc=0, before=())
        air.reach(FAILED)
        air.run(1000)
        powered = air.powered
        self.assertFalse(air.radio)
        air.jump(HOUR - 60000)
        air.run(1000)
        self.assertEqual(air.powered, powered)
        air.jump(60000)
        air.run(1000)
        self.assertEqual(air.powered, powered + 1)

    def test_manual_clock_is_left_alone(self):
        air = self.air(AP("Home"), stored=stored(HOME), before=())
        air.call("m", b"\0")
        self.assertEqual(air.value("automatic", space="!system"), b"\0")
        self.online(air)
        air.run(5000)
        self.assertEqual(air.times, 0)
        air.ask(SYNC)
        air.run(5000, lambda f: f.synced)
        self.assertEqual(air.times, 1)

    def test_deaf_time_server(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        air.ntp = False
        air.ask(SYNC)
        air.reach(ONLINE)
        air.reach(OFF, 45000)  # 10 s for the time and 30 s after it

    # Networks.
    def test_search(self):
        aps = [AP(f"Net {i:02}", number=i, channel=1 + i % 13, rssi=-90 + i) for i in range(40)]
        aps += [AP("Twice", channel=3, number=60, rssi=-80), AP("Twice", channel=9, number=61, rssi=-45),
                AP("", channel=2, number=62), AP("\0\0\0", channel=4, number=63),
                AP("Cafe", password="", channel=13, number=64, rssi=-70, country="PL")]
        air = self.air(*aps)
        self.assertTrue(air.ask(SCAN))
        self.assertEqual(air.facts().state, OFF)
        air.reach(SEARCHING)
        air.run(5000, lambda f: f.state == OFF)
        f = air.facts()
        self.assertEqual(f.near_count, 32)
        names = [n for n, _, _ in f.near]
        self.assertEqual(len(set(names)), 32)
        self.assertEqual(f.near[0], (b"Twice", 3, True))
        self.assertIn((b"Cafe", 2, False), f.near)
        self.assertEqual(names[1:4], [b"Net 39", b"Net 38", b"Net 37"])
        self.assertNotIn(b"Net 09", names)
        self.assertNotIn(b"", names)
        self.assertEqual(f.country, "PL")
        self.assertEqual(air.probes, self.PROBES)
        # Networks that went away leave the list with the next search.
        air.aps = air.aps[38:41]
        air.ask(SCAN)
        air.run(3000)
        self.assertEqual([n for n, _, _ in air.facts().near], [b"Net 39", b"Net 38", b"Twice"])

    def test_search_while_online(self):
        air = self.air(AP("Home"), AP("Other", channel=11, number=2), stored=stored(HOME))
        self.online(air)
        air.ask(SCAN)
        air.run(5000, lambda f: f.near_count == 2)
        air.call("G")
        air.run(20000, lambda f: air.service)
        self.assertEqual(air.service, [(200, 6000, 1)])
        self.assertEqual(air.aps[0].associations, 1)
        # A service that starts during a search waits for its end.
        air.sent.clear()
        air.ask(SCAN)
        air.run(self.AWAY)
        self.assertNotEqual(air.channel, 6)
        air.call("G")
        air.run(20000, lambda f: len(air.service) == 2)
        self.assertEqual(air.service[1], (200, 6000, 1))
        self.assertEqual({c for _, c, d in air.sent if d[0] != 0x40}, {6})

    # What the manager tells about the networks, and Toolkit's search with it.
    def words(self):
        """Every kind of element, and the word for it."""
        element = t3.rsn
        return [
            ("Open", b"", False, "open"), ("Wep", b"", True, "wep"), ("Wpa", WPA1, True, "wpa"),
            ("Both", t.RSN_WPA2 + WPA1, True, "wpa2"), ("Two", t.RSN_WPA2, True, "wpa2"),
            ("Three", t3.WPA3, True, "wpa3"), ("Mixed", t3.TRANSITION, True, "wpa3"),
            ("Mixed too", element([8, 2], 0x80), True, "wpa3"),
            ("Fast", element([4], 0), True, "wpa2"), ("Sha", element([6], 0x80), True, "wpa2"),
            ("Fast SAE", element([9], 0xC0), True, "wpa3"), ("Ext", element([24], 0xC0), True, "wpa3"),
            ("Ext fast", element([25], 0xC0), True, "wpa3"), ("Office", element([1], 0), True, "other"),
            ("Office 5", element([5], 0), True, "other"), ("Broken", b"\x30\x04\x01\x00\x00\x0f", True, "other"),
        ]

    def test_security_words(self):
        aps, want = [], []
        for i, (name, element, privacy, word) in enumerate(self.words()):
            ap = AP(name, password="x" if privacy else "", number=i, channel=1 + i % 13, rssi=-30 - i, rsn=element)
            aps.append(ap)
            want.append((name.encode(), ap.channel, ap.rssi, word))
        air = self.air(*aps)
        air.ask(SCAN)
        air.run(5000, lambda f: not air.networks().searching)
        n = air.networks()
        self.assertEqual(n.near, want)
        self.assertEqual(n.loudest, {c: (r, w) for _, c, r, w in reversed(want)})

    def test_networks_in_step(self):
        aps = [AP(f"Net {i:02}", number=i, channel=1 + i % 13, rssi=-90 + i * 7 % 40,
                  password="" if i % 3 else PASS) for i in range(20)]
        air = self.air(*aps, AP("Twice", channel=3, number=60, rssi=-80), AP("Twice", channel=9, number=61, rssi=-45),
                       AP("Shy", hidden=True, channel=9, number=62, rssi=-20),
                       AP("", channel=5, number=63, rssi=-85, password=""))
        n = air.networks()
        self.assertEqual((n.searching, n.searched, n.joined, n.near, n.loudest), (False, False, None, [], {}))
        air.ask(SCAN)
        self.assertTrue(air.networks().searching)
        air.run(300)
        n = air.networks()
        self.assertEqual((n.searching, n.searched, n.near, n.loudest), (True, False, [], {}))
        air.run(5000, lambda f: not air.networks().searching)
        n = air.networks()
        self.assertTrue(n.searched)
        want = {(ap.name, ap.channel, ap.rssi, "wpa2" if ap.password else "open") for ap in aps}
        self.assertEqual(set(n.near), want | {(b"Twice", 9, -45, "wpa2")})
        self.assertEqual([x[2] for x in n.near], sorted((x[2] for x in n.near), reverse=True))
        self.assertEqual([x[0] for x in n.near], [x[0] for x in air.facts().near])
        for channel in range(1, 14):
            loudest = max((ap for ap in air.aps if ap.channel == channel), key=lambda ap: ap.rssi)
            self.assertEqual(n.loudest[channel], (loudest.rssi, "wpa2" if loudest.password else "open"))
        self.assertEqual(n.loudest[9], (-20, "wpa2"))
        # The next search starts with none of it.
        air.aps = air.aps[:1]
        air.ask(SCAN)
        self.assertEqual(air.networks().near, [])
        air.run(5000, lambda f: not air.networks().searching)
        self.assertEqual((len(air.networks().near), list(air.networks().loudest)), (1, [1]))

    def test_joined(self):
        air = self.air(AP("Home", rssi=-47), stored=stored(HOME))
        self.assertIsNone(air.networks().joined)
        self.online(air)
        self.assertEqual(air.networks().joined, (b"Home", 6, -47, "wpa2"))
        air.ask(WIFI, on=False)
        self.assertIsNone(air.networks().joined)
        # A hidden one has the name it was asked for with, in every answer.
        air = self.air(AP("Shy", hidden=True, channel=11), before=QUIET)
        air.ask(JOIN, "Shy", PASS)
        air.reach(ONLINE)
        self.assertEqual(air.networks().joined[:2], (b"Shy", 11))
        for ap, word in ((SafeAP("Home"), "wpa3"), (SafeAP("Home", mixed=True), "wpa3"), (AP("Home", password=""), "open")):
            air = self.air(ap)
            air.ask(JOIN, "Home", ap.password)
            while air.facts().state != ONLINE:
                self.assertIsNone(air.networks().joined)
                air.run(5)
            self.assertEqual(air.networks().joined[3], word)

    def test_joined_signal(self):
        home = AP("Home", rssi=-47)
        air = self.air(home, AP("Cafe", password="", channel=11, number=2, rssi=-88), stored=stored(HOME))
        self.online(air)
        signal = lambda: air.networks().joined[2]
        bars = air.facts().bars
        self.assertEqual((signal(), bars), (-47, 3))
        # Down and up again: soon close, and then there. The bars are those of the join.
        for level in (-83, -52, -53, -52):
            before, home.rssi, passed = signal(), level, []
            for _ in range(20):
                air.run(100)
                passed.append(signal())
            self.assertEqual(passed, sorted(passed, reverse=level < before))
            self.assertLessEqual(abs(passed[4] - level), max(1, abs(before - level) // 2))
            self.assertEqual(passed[-1], level)
            self.assertEqual(air.facts().bars, bars)
        # One odd frame counts for a quarter, a probe response as well.
        for kind in (0x80, 0x50):
            home.rssi = -92
            air.give(home, bytes([kind]) + home.beacon(False)[1:])
            home.rssi = -52
            air.call("T", struct.pack("<H", 2))
            self.assertEqual(signal(), -62)
            air.run(1500)
            self.assertEqual(signal(), -52)
        # Another access point with the name, louder and on the channel.
        air.aps.append(AP("Home", number=3, rssi=-20))
        for _ in range(10):
            air.run(100)
            self.assertEqual(signal(), -52)
        air.aps.pop()
        # Never out of the range.
        for level, end in ((-128, -127), (9, 0)):
            home.rssi = level
            air.run(3000)
            self.assertEqual(signal(), end)
        # The next network starts from its own.
        air.ask(JOIN, "Cafe")
        self.assertEqual((air.reach(ONLINE).bars, signal()), (1, -88))

    LINES = b"6\t-50\twpa2\tHome\n11\t-60\topen\tCafe\n"

    def scene(self, **k):
        return self.air(AP("Home"), AP("Cafe", password="", channel=11, number=2, rssi=-60), **k)

    def lines(self, air, want=None):
        size, text = air.answer()
        self.assertEqual((size, text), (len(want or self.LINES), want or self.LINES))
        self.assertEqual(air.response()[0], FAILED_REQUEST)
        self.assertEqual(air.facts().holds, 0)

    def test_toolkit_search(self):
        # From idle, with nothing to join and with a network that is not here.
        for known in (None, stored(("Work", PASS) + NOWHERE)):
            air = self.scene(stored=known)
            self.assertEqual(air.request("scan"), PENDING)
            self.lines(air)
        # From idle, with a network to join: the search comes as well.
        air = self.scene(stored=stored(HOME))
        self.assertEqual(air.request("scan"), PENDING)
        self.lines(air)
        # While connected, which stays so.
        air = self.scene(stored=stored(HOME))
        self.online(air)
        self.assertEqual(air.request("scan"), PENDING)
        size, text = air.answer()
        self.assertEqual(text, self.LINES)
        self.assertEqual((air.reach(ONLINE).holds, air.aps[0].associations), (1, 1))
        # While a join is under way, in every phase of it.
        for ms in range(0, 1200, 170):
            air = self.scene()
            air.ask(JOIN, "Home", PASS)
            air.run(ms)
            self.assertEqual(air.request("scan"), PENDING)
            self.lines(air)
            air.reach(ONLINE)
        # Somebody else's search, already on its way.
        air = self.scene()
        air.ask(SCAN)
        air.run(700)
        self.assertEqual(air.request("scan"), PENDING)
        self.lines(air)

    def test_toolkit_search_of_a_crowd(self):
        aps = [AP(f"Net {i:02}", number=i, channel=1 + i % 13, rssi=-90 + i) for i in range(40)]
        air = self.air(*aps, AP("Shy", hidden=True, channel=2, number=60, rssi=-20),
                       AP("Net 39", channel=5, number=61, rssi=-40), AP("", channel=7, number=62, rssi=-88))
        air.request("scan")
        size, text = air.answer()
        got = text.split(b"\n")[:-1]
        want = [b"2\t-20\twpa2\t", b"5\t-40\twpa2\tNet 39", b"1\t-51\twpa2\t"]
        want += [b"%d\t%d\twpa2\tNet %02d" % (1 + i % 13, -90 + i, i) for i in range(38, 9, -1)]
        self.assertEqual(got, want)
        self.assertEqual(len(got), 32)

    def test_toolkit_second_access_point(self):
        """Louder than all that is listed on its channel, though its name is listed on another."""
        air = self.air(AP("Home", rssi=-30), AP("Home", channel=1, number=2, rssi=-40),
                       AP("Cafe", password="", channel=1, number=3, rssi=-70),
                       AP("Bar", password="", channel=3, number=4, rssi=-60), AP("", channel=3, number=5, rssi=-60))
        air.request("scan")
        self.lines(air, b"6\t-30\twpa2\tHome\n1\t-40\twpa2\t\n3\t-60\topen\tBar\n1\t-70\topen\tCafe\n")

    def test_toolkit_names(self):
        names = [b"a\tb\nc\x7f", b"\xff\xfe", b"ok\xc3", "Łąka".encode(), b"x\xc2\x85y", b"\xed\xa0\x80z",
                 "é".encode() * 16]
        aps = []
        for i, name in enumerate(names):
            ap = AP("", password="", channel=1 + i, number=i, rssi=-40 - i)
            ap.name = name
            aps.append(ap)
        air = self.air(*aps)
        air.request("scan")
        got = [line.split(b"\t")[3] for line in air.answer()[1].split(b"\n")[:-1]]
        self.assertEqual(got, [b"a b c ", b"", b"ok", names[3], b"x y", b"z", names[6]])

    def test_toolkit_search_refused(self):
        air = self.scene()
        if self.HIDES:  # The rows are hidden: no radio, no job left.
            air.call("h", b"\1")
            self.assertEqual(air.request("scan"), OFFLINE)
            self.assertEqual(air.response()[0], FAILED_REQUEST)
            air.run(1000)
            self.assertEqual((air.powered, air.facts().holds, air.networks().searching), (0, 0, False))
            air.call("h", b"\0")
        # Wi-Fi is off.
        air.ask(WIFI, on=False)
        self.assertEqual(air.request("scan"), OFFLINE)
        air.run(1000)
        self.assertEqual((air.powered, air.networks().searching), (0, False))
        # The radio does not start, or has no memory.
        air = self.scene()
        air.call("x", b"\1")
        air.request("scan")
        self.assertEqual(air.answer(), (OFFLINE, b""))
        air = self.scene(lend=False)
        air.request("scan")
        self.assertEqual(air.answer(), (OFFLINE, b""))

    def test_toolkit_search_interrupted(self):
        for ms in range(0, 2200, 130):
            for how in ("switch", "recall", "cancel"):
                air = self.scene()
                self.assertEqual(air.request("scan"), PENDING)
                air.run(ms)
                if air.networks().searched:
                    air.close()
                    continue
                if how == "switch":
                    air.ask(WIFI, on=False)
                elif how == "recall":
                    air.recall()
                else:
                    air.call("z")
                    self.assertEqual((air.response()[0], air.facts().holds), (FAILED_REQUEST, 0))
                    # The search goes on by itself, and is good for the next request.
                    self.assertEqual(air.request("scan"), PENDING)
                    self.lines(air)
                    air.close()
                    continue
                self.assertEqual(air.answer(3000), (OFFLINE, b""))
                n = air.networks()
                self.assertEqual((n.searching, n.searched, n.near, n.loudest), (False, False, [], {}))
                if how == "recall":  # Somebody wrote on it meanwhile.
                    air.lend()
                    n = air.networks()
                    self.assertEqual((n.searched, n.near, n.loudest), (False, [], {}))
                    self.assertEqual(air.request("scan"), PENDING)
                    self.lines(air)
                air.close()

    def test_strongest_known(self):
        crowd = [AP(f"X{i}", number=100 + i, channel=1 + i % 13, rssi=-30) for i in range(36)]
        air = self.air(*crowd, AP("Near", channel=11, number=2, rssi=-60),
                       AP("Far", channel=1, number=3, rssi=-80),
                       AP("Near", channel=3, number=4, rssi=-75),
                       stored=stored(("Far", PASS) + NOWHERE, ("Near", PASS) + NOWHERE))
        f = self.online(air)
        self.assertEqual(f.known, [b"Near", b"Far"])
        self.assertEqual(air.known()[0][2:], (11, bytes([2, 0x11, 0x22, 0x33, 0x44, 2])))

    def test_open_twin_is_not_ours(self):
        air = self.air(AP("Home", password="", rssi=-20), stored=stored(HOME))
        air.hold()
        self.assertEqual(air.reach(FAILED).reason, OUT_OF_REACH)
        self.assertEqual(air.aps[0].associations, 0)
        # Nor does it stand in the way of a weaker network that is ours.
        air = self.air(AP("Home", password="", rssi=-20), AP("Work", number=2, channel=1, rssi=-80),
                       stored=stored(("Home", PASS) + NOWHERE, ("Work", PASS) + NOWHERE))
        self.online(air)
        self.assertEqual(air.known()[0][0], b"Work")
        self.assertEqual([d for _, _, d in air.sent if d[0] == 0x40 and b"Home" in d], [])

    def test_hidden_known_network(self):
        air = self.air(AP("Shy", hidden=True, channel=9), stored=stored(HOME, ("Shy", PASS) + NOWHERE))
        self.online(air)
        self.assertEqual(air.known()[0], (b"Shy", PASS, 9, air.aps[0].bssid))
        # Our names were asked for only where something hidden is.
        self.assertEqual({c for _, c, d in air.sent if d[0] == 0x40}, {9})

    def test_join(self):
        air = self.air(AP("New"), AP("Cafe", password="", number=2, channel=1))
        self.assertTrue(air.ask(JOIN, "New", PASS))
        self.assertEqual(air.facts().state, CONNECTING)
        f = air.reach(ONLINE)
        self.assertEqual(f.known, [b"New"])
        air.ask(JOIN, "Cafe")
        self.assertEqual(air.facts().state, CONNECTING)
        self.assertEqual(air.goodbyes, 1)
        self.assertEqual(air.reach(ONLINE).known, [b"Cafe", b"New"])
        # Known: no password needed.
        air.ask(JOIN, "New")
        self.assertEqual(air.reach(ONLINE).known, [b"New", b"Cafe"])
        self.assertEqual([(n, p) for n, p, _, _ in air.known()], [(b"New", PASS), (b"Cafe", "")])

    def test_join_hidden(self):
        air = self.air(AP("Shy", hidden=True))
        air.ask(JOIN, "Shy", PASS)
        self.assertEqual(air.reach(ONLINE).known, [b"Shy"])

    def test_ninth_network_replaces_oldest(self):
        air = self.air(AP("New"), stored=stored(*[(f"N{i}", PASS) + NOWHERE for i in range(8)]))
        air.ask(JOIN, "New", PASS)
        air.reach(ONLINE)
        self.assertEqual([k[0] for k in air.known()], [b"New"] + [b"N%d" % i for i in range(7)])

    # What goes wrong.
    def test_wrong_password_or_absent(self):
        air = self.air(AP("Home"))
        air.ask(JOIN, "Home", "wrong password")
        f = air.reach(FAILED)
        self.assertEqual((f.reason, f.known, air.refused), (WRONG_PASSWORD, [], 0))
        self.assertLess(air.ms, 10000)
        for secret in ("wrong password", "short"):
            self.assertEqual(dict(air.call("f", secret.encode()))["B"], b"\0")
        start = air.ms
        air.ask(JOIN, "Gone", PASS)
        self.assertEqual(air.reach(FAILED).reason, OUT_OF_REACH)
        self.assertLess(air.ms - start, 10000)
        air.ask(JOIN, "Home", "short")
        self.assertEqual(air.reach(FAILED).reason, WRONG_PASSWORD)
        air.ask(JOIN, "Home", PASS)
        air.reach(ONLINE)

    def test_unsupported_security(self):
        air = self.air(AP("Home", rsn=t3.rsn([8], 0)))  # SAE, but no protection
        air.ask(JOIN, "Home", PASS)
        f = air.reach(FAILED)
        self.assertEqual((f.reason, air.refused), (OUT_OF_REACH, 1))
        self.assertEqual(air.aps[0].associations, 0)

    # WPA3.
    def secrets(self, air):
        """The station has neither the password nor a key that WPA2 would take."""
        for secret, count in ((PASS.encode(), 0), (pmk(PASS, b"Home"), 0), (air.aps[0].sae.pmk, 1)):
            self.assertEqual(dict(air.call("f", secret))["B"][0], count)

    def test_wpa3(self):
        air = self.air(SafeAP("Home"))
        air.ask(JOIN, "Home", PASS)
        f = air.reach(ONLINE)
        self.assertEqual((f.known, air.refused), ([b"Home"], 0))
        self.assertEqual(air.known(), [(b"Home", PASS, 6, air.aps[0].bssid)])
        self.secrets(air)
        air.call("G")
        air.run(20000, lambda f: air.service)
        self.assertEqual(air.service, [(200, 6000, 1)])
        # Anybody's goodbye does not end it, silence does. The manager comes back.
        air.hold()
        home = air.aps[0]
        for kind in (0xA0, 0xC0):
            air.give(home, home.mgmt(kind, b"\3\0"))
        air.run(1000)
        self.assertEqual((air.facts().state, home.associations), (ONLINE, 1))
        home.reset()
        home.channel = 11
        air.run(40000, lambda f: home.associations == 2 and f.state == ONLINE)
        self.assertEqual(air.known()[0][2], 11)
        air.recall()

    def test_wpa3_wrong_password(self):
        for mixed in (False, True):
            air = self.air(SafeAP("Home", mixed=mixed))
            air.ask(JOIN, "Home", "wrong password")
            f = air.reach(FAILED)
            self.assertEqual((f.reason, f.known, air.refused), (WRONG_PASSWORD, [], 0))
            self.assertLess(air.ms, 10000)
            self.assertEqual(dict(air.call("f", b"wrong password"))["B"], b"\0")
            # Not a word of WPA2, and one more try than an accident needs.
            self.assertEqual(air.aps[0].algorithms, [3] * 4)
            air.ask(JOIN, "Home", PASS)
            air.reach(ONLINE)

    def test_wpa3_broken(self):
        """No fall back to WPA2, and nobody calls it a wrong password."""
        air = self.air(SafeAP("Home", mixed=True, broken=77))
        air.ask(JOIN, "Home", PASS)
        f = air.reach(FAILED)
        self.assertEqual((f.reason, f.known, air.refused), (OUT_OF_REACH, [], 1))
        self.assertEqual((set(air.aps[0].algorithms), air.aps[0].associations), ({3}, 0))

    def test_wpa3_twins(self):
        """Stronger copies without a password or with WPA2, before and after it."""
        for order in (1, -1):
            for channel in (1, 6, 11):
                aps = [SafeAP("Home", mixed=True, rssi=-80), AP("Home", number=2, channel=channel),
                       AP("Home", password="", number=3, channel=channel, rssi=-20)]
                air = self.air(*aps[::order], stored=stored(HOME))
                self.online(air)
                self.assertEqual([ap.associations for ap in aps], [1, 0, 0])
        # A stronger network of ours still goes first.
        air = self.air(SafeAP("Home", rssi=-80), AP("Work", number=2, channel=1, rssi=-40),
                       stored=stored(HOME, ("Work", PASS) + NOWHERE))
        self.assertEqual(self.online(air).known[0], b"Work")

    def test_wpa3_changed_password_alone(self):
        air = self.air(SafeAP("Home", password="something new"), stored=stored(HOME))
        air.hold()
        self.assertEqual(air.reach(FAILED).reason, WRONG_PASSWORD)
        tries = len(air.aps[0].algorithms)
        air.turns()
        air.run(100000)
        self.assertEqual((air.turns(), len(air.aps[0].algorithms)), (0, tries))

    def test_changed_password_falls_back(self):
        air = self.air(AP("Home", password="something new", rssi=-30),
                       AP("Phone", channel=1, number=2, rssi=-80),
                       stored=stored(HOME, ("Phone", PASS) + NOWHERE))
        self.assertEqual(self.online(air).known, [b"Phone", b"Home"])
        # The list has a new order now. The same service gets back to Phone,
        # also past the stronger network with the wrong password.
        air.run(12000)
        phone = air.aps[1]
        phone.channel = 3
        air.run(40000, lambda f: phone.associations == 2 and f.state == ONLINE)
        self.assertEqual(air.facts().known, [b"Phone", b"Home"])
        air.aps.pop()
        air.reach(FAILED, 40000)

    def test_changed_password_alone(self):
        air = self.air(AP("Home", password="something new"), stored=stored(HOME))
        air.hold()
        self.assertEqual(air.reach(FAILED).reason, WRONG_PASSWORD)
        tries = air.aps[0].associations
        self.assertEqual(tries, 2)
        # Nobody hammers an access point with a bad password, or searches.
        air.turns()
        air.run(100000)
        self.assertEqual(air.turns(), 0)
        self.assertEqual((air.aps[0].associations, air.radio), (tries, False))
        # A new request may try again.
        air.aps[0].password = PASS
        air.hold(False)
        self.online(air)

    def test_no_address(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        air.dhcp = False
        air.ask(JOIN, "Home")
        self.assertEqual(air.reach(FAILED).reason, NO_ADDRESS)
        self.assertEqual(air.facts().link, 0)

    def test_silent_access_point(self):
        air = self.air(AP("Home", silent=True, rssi=-30), AP("Phone", number=2, channel=1),
                       stored=stored(HOME, ("Phone", PASS) + NOWHERE))
        self.assertEqual(self.online(air).known[0], b"Phone")

    # Links that break.
    def test_access_point_returns(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        air.run(12000)
        home, air.aps = air.aps, []
        lost = air.ms
        f = air.reach(FAILED)
        self.assertGreater(air.ms - lost, 9000)  # ten seconds without a beacon
        self.assertEqual((f.reason, f.link), (OUT_OF_REACH, 0))
        air.log.clear()
        air.run(150000)
        starts = [ms for ms, what, on in air.log if on]
        gaps = [b - a for a, b in zip(starts, starts[1:])]
        self.assertGreaterEqual(len(gaps), 4)
        self.assertEqual(gaps, sorted(gaps))
        self.assertGreater(gaps[-1], 30000)
        home[0].channel = 11
        air.aps = home
        air.reach(ONLINE, 70000)
        self.assertEqual(air.known()[0][2], 11)

    def test_changes_channel(self):
        """While connected, and while the radio is off."""
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        air.run(12000)
        air.aps[0].channel = 11
        air.run(20000, lambda f: air.aps[0].associations == 2 and f.state == ONLINE)
        self.assertEqual(air.known()[0][2], 11)
        air.hold(False)
        air.reach(OFF, 45000)
        air.aps[0].channel = 1
        self.online(air)
        self.assertEqual(air.known()[0][2], 1)

    def test_moves_to_the_strongest_after_loss(self):
        air = self.air(AP("Home"), AP("Home", number=2, channel=1, rssi=-85), stored=stored(HOME))
        self.online(air)
        air.run(12000)
        self.assertEqual(air.aps[1].associations, 0)  # not while the link works
        air.aps.pop(0)
        air.run(20000, lambda f: air.aps[0].up and f.state == ONLINE)
        self.assertEqual(air.known()[0][2], 1)

    def test_thrown_out_at_once(self):
        """An access point that ends every connection meets a growing pause."""
        air = self.air(AP("Home"), stored=stored(HOME))
        air.hold()
        start = air.ms
        while air.ms - start < 120000:
            air.run(20)
            if air.facts().state == ONLINE:
                air.give(air.aps[0], air.aps[0].mgmt(0xC0, b"\x02\0"))
                air.aps[0].reset()
        self.assertGreater(air.aps[0].associations, 2)
        self.assertLess(air.aps[0].associations, 9)

    def test_lost_lease_ends_connection(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        air.dhcp = False
        air.jump(DAY + HOUR)
        air.reach(FAILED, 60000)

    def test_garbage(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        seed = 7

        def noise():
            nonlocal seed
            for _ in range(3):
                out = bytearray()
                for _ in range(20 + seed % 400):
                    seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
                    out.append(seed >> 16 & 255)
                kinds = (0x80, 0x50, 0xB0, 0x10, 0x08, 0x88)
                out[0] = kinds[seed % 6]
                if seed & 64:
                    out[4:10], out[10:16], out[16:22] = t.STA, air.aps[0].bssid, air.aps[0].bssid
                    out[1] = 2
                if air.radio:
                    air.give(air.aps[0], bytes(out))

        air.hold()
        for _ in range(2000):
            noise()
            air.run(10)
        air.reach(ONLINE)
        air.call("G")
        for _ in range(300):
            noise()
            air.run(10)
        air.run(20000, lambda f: air.service)
        self.assertEqual(air.service, [(200, 6000, 1)])

    # Requests.
    def test_stop_joining(self):
        air = self.air(AP("Home", silent=True))
        air.ask(JOIN, "Home", PASS)
        air.run(1500)
        self.assertTrue(air.radio)
        air.ask(STOP)
        f = air.facts()
        self.assertEqual((f.state, f.known), (OFF, []))
        self.assertEqual(dict(air.call("f", PASS.encode()))["B"], b"\0")
        air.run(40000)
        self.assertFalse(air.radio)

    def test_forget(self):
        air = self.air(AP("Home"), stored=stored(HOME, ("Work", PASS) + NOWHERE))
        self.online(air)
        air.ask(FORGET, "Work")
        self.assertEqual((air.facts().state, air.facts().known), (ONLINE, [b"Home"]))
        air.ask(FORGET, "Home")
        self.assertEqual((air.goodbyes, air.known()), (1, []))
        self.assertEqual(air.reach(FAILED).reason, OUT_OF_REACH)

    def test_switch(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        air.ask(WIFI, on=False)
        f = air.facts()
        self.assertEqual((air.radio, air.goodbyes, f.on, f.allowed), (False, 1, 0, 0))
        self.assertEqual(air.value("wifi", space="!system"), b"\0")
        self.assertEqual(air.reach(FAILED).reason, NOT_ALLOWED)
        air.call("G")
        air.run(3000, lambda f: air.service)
        self.assertEqual(air.service, [(-100, 0, 1)])
        air.ask(WIFI, on=True)
        air.reach(ONLINE)
        air.call("I", t.STA)
        self.assertEqual(air.facts().on, 1)

    def test_not_for_us(self):
        air = self.air(AP("Home"))
        self.assertFalse(air.ask(6, "Home", PASS))
        self.assertEqual(air.facts().known, [])

    # The memory.
    def test_busy_page(self):
        air = self.air(AP("Home"), stored=stored(HOME), lend=False)
        air.call("G")
        air.run(3000, lambda f: air.service)
        self.assertEqual(air.service, [(-100, 0, 1)])
        self.assertEqual(air.powered, 0)
        air.hold()
        self.assertEqual(air.reach(FAILED).reason, NO_MEMORY)
        air.lend(enough=False)
        air.run(1000)
        self.assertEqual(air.powered, 0)
        air.lend()
        air.reach(ONLINE)
        # Somebody needs the page. The link ends within the call.
        air.recall()
        f = air.facts()
        self.assertEqual((f.state, f.reason, f.link, air.radio, air.goodbyes), (FAILED, NO_MEMORY, 0, False, 1))
        air.run(5000)
        air.call("c")
        air.lend()
        air.reach(ONLINE)

    def test_recall_in_every_phase(self):
        for ms in list(range(0, 4000, 95)):
            air = Air(AP("Home"), stored=stored(HOME), before=QUIET)
            air.ask(SCAN)
            air.ask(JOIN, "Home", PASS) if ms % 2 else air.hold()
            air.call("G")
            air.run(ms)
            air.recall()
            self.assertFalse(air.radio)
            self.assertEqual(air.facts().link, 0)
            air.run(3000, lambda f: air.service)
            # Finished before the recall, or failed by it. Never stuck.
            self.assertIn(air.service[0][0] == 200, (air.requests != [],))
            air.call("c")
            air.lend()
            air.hold()
            air.reach(ONLINE)
            air.close()

    def test_radio_that_does_not_start(self):
        air = self.air(AP("Home"), stored=stored(HOME))
        air.call("x", b"\1")
        air.hold()
        self.assertEqual(air.reach(FAILED).reason, NOT_STARTED)
        air.call("x", b"\0")
        air.reach(ONLINE)

    def test_radio_that_only_listens(self):
        """send() refuses every frame. A search needs none; a join ends."""
        air = self.air(AP("Home", channel=3), AP("Open", "", channel=13, number=2),
                       AP("Shy", hidden=True, channel=9, number=3), stored=stored(HOME, ("Shy", PASS) + NOWHERE))
        air.call("x", b"\4")
        air.ask(SCAN)
        f = air.reach(OFF)
        self.assertEqual({n for n, _, _ in f.near}, {b"Home", b"Open"})
        air.run(40000)
        self.assertFalse(air.facts().radio)
        air.ask(JOIN, "Home", PASS)
        f = air.reach(FAILED, 60000)
        self.assertEqual(f.reason, OUT_OF_REACH)
        # And a service that asks for the network gets its answer.
        air.hold()
        f = air.reach(FAILED, 60000)
        air.hold(False)
        air.run(40000)
        self.assertFalse(air.facts().radio)
        self.assertEqual(air.sent, [])

    def test_crowded_last_channel(self):
        """What the ring still holds at the end of a search counts."""
        air = self.air()
        air.ask(SCAN)
        air.run(5000, lambda f: air.channel == 13)
        air.run(100)
        aps = [AP(f"Net{i}", "", channel=13, number=i) for i in range(30)]
        for ap in aps:
            air.give(ap, ap.beacon(False))
        f = air.reach(OFF)
        self.assertEqual(len(f.near), 30)

    def test_busy_radio(self):
        """The bridge dies when it is polled or asked to send while busy."""
        air = self.air(AP("Home"), stored=stored(HOME))
        air.call("G")
        for i in range(2000):
            air.call("x", bytes([2 * (i % 3 == 0)]))
            air.run(10)
            if air.service:
                break
        self.assertEqual(air.service, [(200, 6000, 1)])

    def test_answer_within_a_burst(self):
        """An answer sent from inside a poll ends the turn's polling."""
        air = self.air(AP("Home"), stored=stored(HOME))
        self.online(air)
        ap = air.aps[0]
        for _ in range(3):  # new keys, with beacons right behind
            air.sent.clear()
            for frame in (ap.message1(), ap.beacon(False), ap.beacon(False)):
                air.call("R", struct.pack("<bB", ap.rssi, ap.channel) + frame)
            air.run(200)
            self.assertGreaterEqual(len(air.sent), 2)
        air.call("G")
        air.run(20000, lambda f: air.service)
        self.assertEqual((air.service, ap.associations), ([(200, 6000, 1)], 1))

    # The cable has no internet by design.
    def test_cable_is_never_used(self):
        air = self.air(stored=stored(HOME))
        self.assertEqual(dict(air.call("X"))["B"], b"\1")
        air.call("G")
        air.run(5000, lambda f: air.service)
        self.assertEqual(air.service, [(-100, 0, 1)])
        self.assertEqual(air.facts().cable, 0)
        air.aps.append(AP("Home"))
        air.call("G")
        air.run(20000, lambda f: len(air.service) == 2)
        self.assertEqual(air.service[1], (200, 6000, 1))
        self.assertEqual(air.facts().cable, 0)

    # The release's bytes.
    def test_release_store(self):
        good = stored(("Home", PASS, 6, b"\2\3\4\5\6\7"), ("Cafe", "") + NOWHERE)
        air = self.air(stored=good)
        self.assertEqual(air.facts().known, [b"Home", b"Cafe"])
        self.assertEqual(dict(air.call("K"))["K"], good)
        for blob in (b"\2" + good[1:], good[:1] + b"\x09" + good[2:], good[:-1], good + b"\0"):
            air.call("K", blob)
            air.call("I", t.STA)
            self.assertEqual(air.facts().known, [])
        # One bad record does not take the others with it.
        bad = stored(("Home", "short") + NOWHERE, ("Cafe", "") + NOWHERE, ("Cafe", PASS) + NOWHERE,
                     ("Work", PASS) + NOWHERE)
        air.call("K", bad)
        air.call("I", t.STA)
        self.assertEqual(air.facts().known, [b"Cafe", b"Work"])

    def test_full_store(self):
        air = self.air(AP("New"))
        air.fill()
        air.ask(JOIN, "New", PASS)
        f = air.reach(ONLINE)
        self.assertEqual((f.known, air.unsaved), ([b"New"], 1))

    # The list as the Portal changes it.
    def test_remembered(self):
        """A new network goes to the end and starts no radio by itself."""
        air = self.air(AP("Home"), AP("Cafe", number=2, channel=1), stored=stored(HOME))
        self.assertEqual(air.listed(), [("Home", True)])
        self.assertEqual((air.remember("Cafe", PASS), air.remember("Open")), (KEPT, KEPT))
        self.assertEqual(air.listed(), [("Home", True), ("Cafe", True), ("Open", False)])
        self.assertEqual([(n, p) for n, p, _, _ in air.known()], [(b"Home", PASS), (b"Cafe", PASS), (b"Open", "")])
        air.run(40000)
        self.assertEqual((air.powered, air.facts().state), (0, OFF))
        self.assertEqual(air.facts().known, [b"Home", b"Cafe", b"Open"])
        air.aps[0].silent = True
        self.assertEqual(self.online(air).known[0], b"Cafe")

    def test_remembered_first(self):
        """The first one there is waits for a service that asks for a network."""
        air = self.air(AP("Home"))
        air.hold()
        air.run(3000)
        self.assertEqual(air.facts().state, FAILED)
        self.assertEqual(air.remember("Home", PASS), KEPT)
        air.run(3000)
        self.assertEqual((air.radio, air.facts().state), (False, FAILED))
        air.hold(False)
        air.hold()
        self.assertEqual(air.reach(ONLINE).known, [b"Home"])

    def test_new_password(self):
        """In its place, and the connection that there is stays."""
        air = self.air(AP("Home"), AP("Work", password="other password", number=2, channel=1),
                       stored=stored(("Work", PASS) + NOWHERE, HOME))
        self.online(air)
        self.assertEqual(air.facts().known, [b"Home", b"Work"])
        left = air.goodbyes
        self.assertEqual((air.remember("Work", "other password"), air.remember("Home", "changed there")), (KEPT, KEPT))
        air.run(3000)
        self.assertEqual((air.facts().state, air.goodbyes), (ONLINE, left))
        self.assertEqual([(n, p) for n, p, _, _ in air.known()], [(b"Home", "changed there"), (b"Work", "other password")])
        self.assertEqual(air.remember("Work"), KEPT)
        self.assertEqual(air.listed(), [("Home", True), ("Work", False)])

    def test_new_password_after_a_wrong_one(self):
        """One that was refused is tried again with the new password, by the next service that asks."""
        air = self.air(AP("Home"), stored=stored(("Home", "wrong password") + NOWHERE))
        air.hold()
        air.reach(FAILED)
        self.assertEqual(air.remember("Home", PASS), KEPT)
        air.hold(False)
        air.hold()
        self.assertEqual(air.reach(ONLINE).known, [b"Home"])
        self.assertEqual(air.known()[0][1], PASS)

    def test_new_password_while_joining(self):
        """The join that is under way does not put the old one back."""
        air = self.air(AP("Home"), stored=stored(HOME))
        air.hold()
        air.reach(CONNECTING)
        self.assertEqual(air.remember("Home", "changed there"), KEPT)
        air.run(20000, lambda f: f.state == ONLINE)
        self.assertEqual([(n, p) for n, p, _, _ in air.known()], [(b"Home", "changed there")])

    def test_remember_limits(self):
        full = [(f"N{i}", PASS) for i in range(8)]
        air = self.air(stored=stored(*[one + NOWHERE for one in full]))
        self.assertEqual(air.remember("New", PASS), MANY)
        self.assertEqual(air.remember("N7", "p" * 63), KEPT)
        for name, password in (("", PASS), ("N1", "1234567"), ("N1", "p" * 64)):
            self.assertEqual(air.remember(name, password), BAD)
        self.assertEqual(air.forget("New"), BAD)
        full[7] = ("N7", "p" * 63)
        self.assertEqual([(n.decode(), p) for n, p, _, _ in air.known()], full)
        self.assertEqual(air.forget("N3"), KEPT)
        self.assertEqual(air.remember("a" * 32, "12345678"), KEPT)
        self.assertEqual([n for n, _ in air.listed()], ["N0", "N1", "N2", "N4", "N5", "N6", "N7", "a" * 32])

    def test_forgotten(self):
        air = self.air(AP("Home"), stored=stored(HOME, ("Work", PASS) + NOWHERE))
        self.online(air)
        self.assertEqual((air.forget("Work"), air.facts().state, air.goodbyes), (KEPT, ONLINE, 0))
        self.assertEqual((air.forget("Home"), air.known()), (KEPT, []))
        self.assertEqual((air.listed(), air.unsaved), ([], 0))
        self.assertEqual((air.reach(FAILED).reason, air.goodbyes), (OUT_OF_REACH, 1))

    def test_portal_with_a_full_store(self):
        """What cannot be saved changes nothing, also not in memory. The list has one size, so once it is
        there every change to it can be saved."""
        air = self.air()
        air.fill()
        self.assertEqual((air.remember("New", PASS), air.listed(), air.facts().known), (UNSAVED, [], []))
        self.assertEqual(air.forget("New"), BAD)
        air = self.air(AP("Home"), stored=stored(HOME))
        air.fill()
        self.assertEqual((air.remember("New", PASS), air.remember("Home", "changed there"), air.forget("Home")), (KEPT,) * 3)
        self.assertEqual([(n, p) for n, p, _, _ in air.known()], [(b"New", PASS)])


if __name__ == "__main__":
    unittest.main()
