"""Espressif's closed Wi-Fi driver under the system, on virtual time.

The access points and the servers are test_wifi_manager.py's, and so are most
of the cases: known networks, choosing, waiting, DHCP and the clock are one
implementation for both radios. Below the manager are vendor/air.c, the rings,
and on a second CPU network.c, station.c, the supplicant and a model of the
library (vendor_path.c). Nothing here opens a network or a device.
"""
import re
import struct
import unittest

import test_wifi_manager as m

t = m.t
POINT, AFTER, HOW, JAM = range(4)
FAILS, HANGS, FAULTS, SLEEPS, LATE, UNSAID = range(1, 7)
ALWAYS = 16
POINTS = """none init mode start scan scanning record config connect auth assoc key joined send receive free signal
leave stop deinit power""".split()
LAST = "leave", "stop", "deinit"
WEAK, REFUSED, DOUBT = 9, 10, 11  # link_reason_t
SLEEP, ARENA = 0, 1
COUNTS = "starts searches joins delivered freed no_buffer taken full most_held heap heap_most troubles runs renews".split()
STOP_MS = 700  # VA_STOP_MS and a turn or two
# A line of the log: milliseconds, a word, and up to three more with a number each.
LINE = re.compile(rb"@wifi \d+ [a-z]+(?: [a-z]+ (?:-?\d{1,6}|[0-9a-f]{1,8})){1,3}\n")


class Air(m.Air):
    longest = 0

    def __init__(self, *a, **k):
        self.lines = []
        super().__init__(*a, **k)

    def take(self, out):
        """The library leaves with a disassociation, the access points here know a deauthentication."""
        for kind, d in out:
            if kind == "P":
                self.longest = max(self.longest, len(d))
            elif kind == "L":
                assert LINE.fullmatch(d) and len(d) < 64, d
                self.lines.append(d.decode())
        super().take([(k, b"\xC0" + d[1:]) if k == "F" and d[0] == 0xA0 else (k, d) for k, d in out])

    def call(self, kind, payload=b""):
        if kind == "x":  # the radio does not start
            super().call("y", bytes([POINT, POINTS.index("start")]))
            kind, payload = "y", bytes([HOW, FAILS | ALWAYS if payload[0] & 1 else 0])
        return super().call(kind, payload)

    def ask(self, what, *a, **k):
        ours = super().ask(what, *a, **k)
        if what in (m.JOIN, m.FORGET, m.WIFI):
            self.run(20)  # a goodbye takes a moment to leave
        return ours

    def turn(self, knob, value):
        self.take(self.call("y", bytes([knob, value])))

    def trouble(self, point, how, after=0):
        self.turn(POINT, POINTS.index(point))
        self.turn(AFTER, after)
        self.turn(HOW, how)

    def counts(self):
        c = type("Counts", (), {})()
        for kind, d in self.call("Y"):
            if kind == "y":
                for name, value in zip(COUNTS, struct.unpack("<14I", d)):
                    setattr(c, name, value)
        return c

    def log_lines(self):
        """The steps of the log since the last question, each with its numbers."""
        lines, self.lines = self.lines, []
        out = []
        for line in lines:
            words = line.split()[2:]
            out.append((words[0], *words[2::2]))
        return out

    def told(self):
        """And of those the ends that were not orderly. A line goes every 50 ms, forty wait at most."""
        self.run(2200)
        return [step for step in self.log_lines() if step[0] in ("cut", "fault")]

    def sleep(self, closed):
        self.take(self.call("s", bytes([closed])))

    def secret(self, value):
        """How often it is in the lent memory and the library's static data."""
        return dict(self.call("f", value))["B"][0]

    def fetch(self, secure=False, ms=30000):
        self.service.clear()
        self.call("G", b"s" if secure else b"")
        self.run(ms, lambda f: self.service)
        return self.service[0]


m.Air = Air
AP, SafeAP, HOME, NOWHERE, PASS = m.AP, m.SafeAP, m.HOME, m.NOWHERE, m.PASS
PAGE, SECURE_PAGE = (200, 6000, 1), (200, 40000, 1)


class Renewing(AP):
    """Changes the group's key while the station is there. It sends to everybody with the newest."""
    gtk, gtk_id = bytes(range(0x30, 0x40)), 1
    keys = answered = shouted = 0

    def key(self, message):
        if not message["info"] & t.PAIRWISE:
            assert t.mic_ok(self.keys[:16], message["raw"])
            self.answered += message["replay"] == self.replay
            return []
        self.keys = self.waiting or self.keys
        return super().key(message)

    def renew(self):
        self.gtk, self.gtk_id = bytes(b + 16 for b in self.gtk), 3 - self.gtk_id
        self.replay += 1
        self.shouted = 0
        wrapped = t.key_wrap(self.keys[16:32], t.pad_key_data(t.gtk_kde(self.gtk_id, self.gtk)))
        info = t.INFO_V2 | t.ACK | t.MIC | t.SECURE | t.ENCRYPTED
        frame = t.eapol_key(info, self.replay, bytes(32), wrapped, kck=self.keys[:16])
        return self.data(t.SNAP + b"\x88\x8e" + frame, self.bssid, True)

    def shout(self, ether):
        self.shouted += 1
        head = bytes([8, 2, 0, 0]) + b"\xff" * 6 + self.bssid + ether[6:12] + b"\0\0"
        return t.ccmp_encrypt(self.gtk, head, t.SNAP + ether[12:], self.shouted, self.gtk_id)


class Lending(Air):
    """Its DHCP server lends for `lease` seconds, and may answer to everybody, as some do unasked."""
    lease, loud = 86400, False

    def __init__(self, *a, **k):
        self.asked = []  # the kind, the address the station has, and where it sent this
        super().__init__(*a, **k)

    def ethernet(self, ap, frame):
        if frame[12:14] == b"\x08\x00" and frame[23] == 17 and frame[36:38] == b"\0\x43":
            m_ = frame[42:]
            assert m_[10:12] == b"\0\0", "it can hear an answer to itself alone"
            self.asked.append((m_[242], m_[12:16], frame[30:34]))
        super().ethernet(ap, frame)

    def dhcp_server(self, m_):
        answer = super().dhcp_server(m_)
        return answer and answer.replace(b"\x33\4" + struct.pack(">I", 86400), b"\x33\4" + struct.pack(">I", self.lease))

    def to_station(self, ether):
        if not self.loud or ether[34:36] != b"\0\x43":
            return super().to_station(ether)
        everybody = m.udp(m.ROUTER, 67, b"\xff" * 4, 68, ether[42:], mac=b"\xff" * 6)
        for ap in self.aps:
            if ap.up and ap.channel == self.channel:
                self.give(ap, ap.shout(everybody))


class NetworkTest(m.ManagerTest):
    PROBES, AWAY = 13, 200
    HIDES = False

    def home(self, *aps, **k):
        return self.air(*(aps or (AP("Home"),)), stored=m.stored(HOME), **k)

    def off(self, air, ms=STOP_MS):
        """The driver is gone, and nothing of it is left."""
        air.run(ms, lambda f: not air.counts().runs)
        self.assertFalse(air.radio)

    # The same cases as for our own radio, where the library does or tells something else.
    def test_hidden_known_network(self):
        air = self.air(AP("Shy", hidden=True, channel=9), stored=m.stored(HOME, ("Shy", PASS) + NOWHERE))
        self.online(air)
        self.assertEqual(air.known()[0], (b"Shy", PASS, 9, air.aps[0].bssid))

    def test_no_address(self):
        air = self.home()
        air.dhcp = False
        air.ask(m.JOIN, "Home")
        self.assertEqual(air.reach(m.FAILED, 30000).reason, m.NO_ADDRESS)
        self.assertEqual(air.facts().link, 0)

    def secrets(self, air):
        """The library keeps them as long as it is on, see the next case."""

    def test_stop_joining(self):
        air = self.air(AP("Home", silent=True))
        air.ask(m.JOIN, "Home", PASS)
        air.run(1500)
        air.ask(m.STOP)
        self.assertEqual((air.facts().state, air.facts().known), (m.OFF, []))
        air.run(40000)
        self.off(air)
        self.assertEqual(air.secret(PASS.encode()), 0)

    def test_remembered_anew(self):
        """What was seen of a network goes with it: one added again may have another router."""
        air = self.home(SafeAP("Home"))
        self.online(air)
        self.assertNotEqual(air.value("wpa3"), bytes(32))
        air.aps[0].silent = True
        self.assertEqual((air.forget("Home"), air.remember("Home", PASS)), (m.KEPT, m.KEPT))
        self.assertEqual(air.value("wpa3"), bytes(32))
        air.hold(False)
        self.off(air, 45000)
        air.aps[:] = [AP("Home")]
        self.assertEqual(self.online(air).known, [b"Home"])

    def test_password_leaves_memory(self):
        for ap in AP("Home"), SafeAP("Home"):
            air = self.home(ap)
            self.online(air)
            sent = m.ROUTER_MAC + t.STA + b"\x08\0\x45"
            keys = [PASS.encode(), m.pmk(PASS, b"Home") if type(ap) is AP else ap.sae.pmk, ap.tk, sent]
            # The library needs them, wherever it is, and has the password twice. Ours have forgotten it.
            if air.counts().renews:  # else this compiler hides the static data
                self.assertTrue(all(map(air.secret, keys)))
                self.assertEqual(air.secret(keys[0]), 2)
            air.hold(False)
            air.reach(m.OFF, 45000)
            self.off(air)
            self.assertEqual([air.secret(k) for k in keys], [0, 0, 0, 0])

    def test_security_words(self):
        kinds = [("Open", b"", False, "open"), ("Wep", b"", True, "wep"), ("Wpa", m.WPA1, True, "wpa"),
                 ("Both", t.RSN_WPA2 + m.WPA1, True, "wpa2"), ("Two", t.RSN_WPA2, True, "wpa2"),
                 ("Three", m.t3.WPA3, True, "wpa3"), ("Mixed", m.t3.TRANSITION, True, "wpa3"),
                 ("Office", m.t3.rsn([1], 0), True, "other")]
        aps = [AP(name, password="x" if privacy else "", number=i, channel=1 + i, rssi=-30 - i, rsn=element)
               for i, (name, element, privacy, _) in enumerate(kinds)]
        air = self.air(*aps)
        air.ask(m.SCAN)
        air.run(5000, lambda f: not air.networks().searching)
        self.assertEqual(air.networks().near, [(ap.name, ap.channel, ap.rssi, k[3]) for ap, k in zip(aps, kinds)])

    def test_cipher_we_do_not_have(self):
        """A known network with TKIP alone is on the list, and nobody asks to be let in there."""
        ccmp, tkip = b"\0\x0f\xac\4", b"\0\x0f\xac\2"
        air = self.home(AP("Home", rsn=t.RSN_WPA2.replace(ccmp, tkip)))
        air.hold()
        self.assertEqual(air.reach(m.FAILED).reason, m.OUT_OF_REACH)
        self.assertEqual([n[0] for n in air.networks().near], [b"Home"])
        self.assertNotIn("join", [s[0] for s in self.steps(air)])

    def test_joined_signal(self):
        home = AP("Home", rssi=-47)
        air = self.home(home)
        self.online(air)
        air.run(1500)
        self.assertEqual(air.networks().joined[2], -47)
        for level in -83, -52, -100:
            home.rssi = level
            air.run(2500)
            self.assertEqual(air.networks().joined[2], level)

    def test_wrong_password_or_absent(self):
        air = self.air(AP("Home"))
        air.ask(m.JOIN, "Home", "wrong password")
        f = air.reach(m.FAILED)
        # A silent router looks the same to the library.
        self.assertEqual((f.reason, f.known, air.refused), (DOUBT, [], 0))
        self.assertEqual(air.aps[0].associations, 2)
        self.assertLess(air.ms, 18500)
        start = air.ms
        air.ask(m.JOIN, "Gone", PASS)
        self.assertEqual(air.reach(m.FAILED).reason, m.OUT_OF_REACH)
        self.assertLess(air.ms - start, 10000)
        air.ask(m.JOIN, "Home", "short")
        self.assertEqual(air.reach(m.FAILED).reason, m.WRONG_PASSWORD)
        air.ask(m.JOIN, "Home", PASS)
        air.reach(m.ONLINE)

    def test_wpa3_wrong_password(self):
        for mixed in (False, True):
            air = self.air(SafeAP("Home", mixed=mixed))
            air.ask(m.JOIN, "Home", "wrong password")
            f = air.reach(m.FAILED)
            self.assertEqual((f.reason, f.known, air.refused), (DOUBT, [], 0))
            self.assertEqual((set(air.aps[0].algorithms), air.aps[0].associations), ({3}, 0))
            air.ask(m.JOIN, "Home", PASS)
            air.reach(m.ONLINE)

    def test_wpa3_broken(self):
        """No fall back to WPA2, and no doubt about a password that nobody has asked for yet."""
        air = self.air(SafeAP("Home", mixed=True, broken=77))
        air.ask(m.JOIN, "Home", PASS)
        f = air.reach(m.FAILED, 40000)
        self.assertEqual((f.reason, f.known), (REFUSED, []))
        self.assertEqual((set(air.aps[0].algorithms), air.aps[0].associations), ({3}, 0))

    def test_changed_password_alone(self):
        for ap in AP("Home", password="something new"), SafeAP("Home", password="something new"):
            air = self.home(ap)
            air.hold()
            self.assertEqual(air.reach(m.FAILED).reason, DOUBT)
            # It may be the signal, so there is another try, after longer and longer.
            air.sent.clear()
            air.run(100000)
            tries = sum(d[0] == 0xB0 and d[26] == 1 for _, _, d in air.sent)
            self.assertIn(tries, range(1, 11))
            ap.password = PASS
            air.hold(False)
            self.online(air)

    def test_recall_in_every_phase(self):
        """The memory is taken away: within the second that the arena waits it is empty, and all is well after it."""
        for ms in range(0, 4600, 115):
            air = Air(AP("Home"), stored=m.stored(HOME), before=m.QUIET)
            self.addCleanup(air.close)
            air.ask(m.SCAN)
            air.ask(m.JOIN, "Home", PASS) if ms % 2 else air.hold()
            air.call("G")
            air.run(ms)
            air.recall()  # the bridge looks at every byte
            c = air.counts()
            self.assertEqual((c.runs, c.delivered - c.freed), (0, 0), ms)
            self.assertFalse(air.radio)
            self.assertEqual(air.facts().link, 0)
            self.assertEqual(air.told(), [], ms)
            air.run(25000, lambda f: air.service)
            if air.service[0][0] == 200:
                self.assertEqual(air.service[0], PAGE)
            air.call("c")
            air.lend()
            air.hold()
            air.reach(m.ONLINE)
            self.assertEqual(air.fetch(), PAGE)

    # What is new.
    def test_download_under_tls(self):
        for ap in AP("Home"), SafeAP("Home"), SafeAP("Home", mixed=True), AP("Home", password=""):
            air = self.air(ap)
            air.ask(m.JOIN, "Home", ap.password)
            air.reach(m.ONLINE)
            self.assertEqual(air.fetch(True), SECURE_PAGE)
            self.assertEqual(air.fetch(), PAGE)
            c = air.counts()
            self.assertEqual((c.joins, ap.associations, air.told()), (1, 1, []))
            self.assertGreater(c.delivered, 30)
            self.assertLessEqual(c.most_held, 6)
            self.assertEqual(air.longest, 1514)  # all of an Ethernet frame

    def test_from_settings(self):
        """The owner's way: switch on, look at the list, pick, type a wrong password and then the right one."""
        home, other = SafeAP("Home", mixed=True, channel=11, rssi=-58), AP("Cafe", password="", number=2, channel=3)
        air = self.air(home, other, before=m.QUIET)
        air.ask(m.WIFI)
        air.run(1000)
        air.ask(m.WIFI, on=True)
        air.ask(m.SCAN)
        air.run(6000, lambda f: air.networks().searched)
        self.assertEqual([(n[0], n[3]) for n in air.networks().near], [(b"Cafe", "open"), (b"Home", "wpa3")])
        air.ask(m.JOIN, "Home", "wrong password")
        self.assertEqual((air.reach(m.FAILED).reason, air.facts().known), (DOUBT, []))
        air.ask(m.JOIN, "Home", PASS)
        air.reach(m.ONLINE)
        self.assertEqual((air.known()[0][:3], home.associations, other.associations), ((b"Home", PASS, 11), 1, 0))
        self.assertGreater(air.leases, 1)
        before = air.lookups
        self.assertEqual(air.fetch(True), SECURE_PAGE)
        self.assertGreater(air.lookups, before)
        steps = air.log_lines()
        self.assertEqual([s[0] for s in steps if s[0] in ("search", "link", "up", "address", "server", "cut")],
                         ["search", "link", "link", "up", "address", "server"])

    def test_everybody(self):
        """A broadcast under the group key, as ARP needs it, and an answer."""
        air = self.home()
        self.online(air)
        ap, everybody = air.aps[0], b"\xff" * 6
        question = t.SNAP + b"\x08\x06" + struct.pack(">HHBBH", 1, 0x800, 6, 4, 1) + m.ROUTER_MAC + m.ROUTER + bytes(6) + m.CLIENT
        answers = []
        air.ethernet = lambda ap, frame: answers.append(frame)
        for pn, to in (1, everybody), (2, b"\x01\x00\x5e\x00\x00\xfb"):
            head = bytes([8, 2, 0, 0]) + to + ap.bssid + m.ROUTER_MAC + b"\0\0"
            air.give(ap, t.ccmp_encrypt(bytes(range(0x30, 0x40)), head, question, pn, 1))
            air.run(50)
        arp = [f for f in answers if f[12:14] == b"\x08\x06" and f[21] == 2]
        self.assertEqual(arp[0][:12] + arp[0][22:32], m.ROUTER_MAC + t.STA + t.STA + m.CLIENT)

    def lending(self, **k):
        air = Lending(Renewing("Home"), stored=m.stored(HOME))
        self.addCleanup(air.close)
        for name, value in k.items():
            setattr(air, name, value)
        air.hold()
        air.reach(m.ONLINE)
        return air

    def test_address_to_us_or_to_everybody(self):
        """The answers come under the pairwise key or under the group's, whatever we ask for."""
        nowhere, everywhere = bytes(4), b"\xff" * 4
        for loud in False, True:
            air = self.lending(loud=loud)
            self.assertEqual(air.asked, [(1, nowhere, everywhere), (3, nowhere, everywhere)])
            self.assertEqual(air.aps[0].shouted, 2 * loud)
            self.assertEqual(air.fetch(True), SECURE_PAGE)

    def test_address_renewed(self):
        """After half of the lease, from its server, and nobody notices."""
        for loud in False, True:
            air = self.lending(lease=130, loud=loud)
            air.asked.clear()
            before = air.ms
            air.run(75000, lambda f: air.asked)
            self.assertAlmostEqual(air.ms - before, 65000, delta=3000)
            air.run(140000)
            # Every time the lease begins again. Without the answer it would have ended by now.
            self.assertGreaterEqual(len(air.asked), 3)
            self.assertEqual(set(air.asked), {(3, m.CLIENT, m.ROUTER)})
            self.assertEqual((air.facts().state, air.aps[0].associations), (m.ONLINE, 1))
            self.assertEqual(air.fetch(), PAGE)
            # A server that is gone: the address goes with the lease, and not before.
            air.dhcp = False
            air.run(60000)
            self.assertEqual(air.facts().state, m.ONLINE)
            air.reach(m.FAILED, 150000)

    def test_group_key_renewed(self):
        """Twice in the middle of a download, which goes on. What comes under the new key is heard."""
        air = self.lending(loud=True)
        ap = air.aps[0]
        air.service.clear()
        air.call("G", b"s")
        for turn in 1, 2:
            air.run(150)
            self.assertEqual(air.service, [])
            air.give(ap, ap.renew())
            air.run(50)
            self.assertEqual(ap.answered, turn)
        air.run(30000, lambda f: air.service)
        self.assertEqual(air.service[0], SECURE_PAGE)
        question = (b"\xff" * 6 + m.ROUTER_MAC + b"\x08\x06" + struct.pack(">HHBBH", 1, 0x800, 6, 4, 1)
                    + m.ROUTER_MAC + m.ROUTER + bytes(6) + m.CLIENT)
        answers = []
        air.ethernet = lambda ap, frame: answers.append(frame[12:14] == b"\x08\x06" and frame[21] == 2)
        air.give(ap, ap.shout(question))
        air.run(50)
        self.assertEqual(sum(answers), 1)
        ap.gtk = bytes(16)
        air.give(ap, ap.shout(question))
        air.run(50)
        self.assertEqual((sum(answers), ap.associations, air.told()), (1, 1, []))

    def test_never_with_less(self):
        """An access point with our network's name and less than it had, alone and louder."""
        for ours, less in ((SafeAP("Home"), AP("Home", number=2, rssi=-20)),
                           (SafeAP("Home"), AP("Home", password="", number=2, rssi=-20)),
                           (AP("Home"), AP("Home", password="", number=2, rssi=-20))):
            air = self.air(ours)
            air.ask(m.JOIN, "Home", PASS)
            air.reach(m.ONLINE)
            air.recall()
            air.call("I", t.STA)  # it is remembered over a restart
            air.call("c")
            air.lend()
            ours.reset()
            air.aps = [less]
            air.hold()
            self.assertEqual(air.reach(m.FAILED, 30000).reason, m.OUT_OF_REACH)
            air.run(60000)
            self.assertEqual(less.associations, 0)
            self.assertEqual([d for _, _, d in air.sent if d[0] == 0xB0 and d[4:10] == less.bssid], [])
            air.aps = [less, ours]
            air.reach(m.ONLINE, 70000)
            self.assertEqual((less.associations, ours.associations), (0, 2))
        # A network that had a choice may lose it, but not while it still offers WPA3.
        ours, less = SafeAP("Home", mixed=True, rssi=-80), AP("Home", number=2, rssi=-20)
        air = self.air(ours, less)
        air.ask(m.SCAN)
        air.run(5000, lambda f: air.networks().searched)
        air.ask(m.JOIN, "Home", PASS)
        air.reach(m.ONLINE)
        for _ in range(2):
            air.hold()
            air.run(12000)
            air.ask(m.WIFI, on=False)
            air.ask(m.WIFI, on=True)
            air.reach(m.ONLINE)
        self.assertEqual((ours.associations, less.associations), (3, 0))
        air.aps.remove(ours)
        air.run(40000, lambda f: less.associations and f.state == m.ONLINE)

    def test_only_what_was_picked_is_open(self):
        air = self.air(AP("Cafe", password=""), AP("Home", password="", number=2, channel=1), stored=m.stored(HOME))
        air.hold()
        air.reach(m.FAILED)
        air.run(30000)
        self.assertEqual([ap.associations for ap in air.aps], [0, 0])
        # And one that was picked as an open one takes no part in a secured one.
        air = self.air(AP("Cafe"))
        air.ask(m.JOIN, "Cafe")
        self.assertEqual(air.reach(m.FAILED).reason, m.OUT_OF_REACH)
        self.assertEqual((air.aps[0].associations, air.refused), (0, 1))

    def test_the_library_says_no(self):
        """The reasons that it has numbers for become words that claim no more."""
        class Full(AP):
            def heard(self, frame):
                if frame[0] == 0 and frame[4:10] == self.bssid:
                    return [self.mgmt(0x10, struct.pack("<HHH", 0x11, 17, 0))]
                return super().heard(frame)

        for ap, reason in (Full("Home"), REFUSED), (AP("Home", silent=True), WEAK):
            air = self.air(ap)
            air.ask(m.JOIN, "Home", PASS)
            self.assertEqual(air.reach(m.FAILED).reason, reason)
            tries = [ms for ms, _, d in air.sent if d[0] == 0xB0]
            if reason == REFUSED:  # and it rests longer each time
                self.assertAlmostEqual(tries[2] - tries[1] - (tries[1] - tries[0]), 500, delta=20)

    def test_ends_in_the_middle(self):
        """Thrown out, or lost, during a download. The service hears of it, and the next one works."""
        for how in "goodbye", "silence":
            air = self.home()
            self.online(air)
            self.assertEqual(air.fetch(), PAGE)
            home = air.aps[0]
            air.service.clear()
            air.call("G", b"s")
            air.run(300)
            self.assertEqual(air.service, [])
            if how == "goodbye":
                air.give(home, home.mgmt(0xC0, b"\2\0"))
                home.reset()
            else:
                air.aps = []
            air.run(40000, lambda f: air.service)
            air.aps = [home]
            air.reach(m.ONLINE, 70000)
            self.assertEqual(air.fetch(True), SECURE_PAGE)
            self.assertEqual(home.associations, 2)

    def test_stop_in_every_phase(self):
        """Switched off, or closed for sleep. Within the limit the driver is gone, in order."""
        for i, ms in enumerate(range(5, 4600, 115)):
            air = Air(AP("Home"), stored=m.stored(HOME), before=m.QUIET)
            self.addCleanup(air.close)
            air.hold()
            air.call("G", b"s")
            air.run(ms)
            air.sleep(True) if i % 2 else air.ask(m.WIFI)
            self.assertEqual(air.facts().link, 0)
            starting = not air.radio and air.counts().starts
            self.off(air, 3200 if starting else STOP_MS)
            c = air.counts()
            self.assertEqual((c.delivered - c.freed, c.troubles, air.told()), (0, 0, []), ms)
            self.assertLessEqual(c.starts, 1)
            air.run(1000)
            self.assertEqual(air.counts().runs, 0)
            air.sleep(False) if i % 2 else air.ask(m.WIFI, on=True)
            air.reach(m.ONLINE)
            self.assertEqual(air.fetch(), PAGE)

    def test_goodbye(self):
        air = self.home()
        self.online(air)
        air.call("G", b"s")
        air.run(200)
        air.ask(m.WIFI)
        self.off(air)
        self.assertEqual((air.goodbyes, air.aps[0].up), (1, False))
        self.assertEqual(air.told(), [])

    # The driver dies.
    def test_death_at_every_point(self):
        for point in [p for p in POINTS[1:] if p not in LAST]:
            for how in HANGS, FAULTS, SLEEPS:
                with self.subTest(point=point, how=how):
                    air = self.home()
                    if not air.counts().renews:
                        self.skipTest("this compiler cannot renew the library's data")
                    air.trouble(point, how)
                    air.hold()
                    air.call("G")
                    air.run(20000, lambda f: air.counts().troubles)
                    at = air.ms
                    air.run(25000, lambda f: not air.counts().runs)
                    if how == FAULTS:
                        self.assertLessEqual(air.ms - at, 110)
                    elif how == HANGS:
                        self.assertLessEqual(air.ms - at, 3300)
                    self.assertFalse(air.radio)
                    f = air.facts()
                    self.assertEqual((f.state, f.reason, f.link), (m.FAILED, m.NOT_STARTED, 0))
                    told, starting = air.told(), point in ("init", "mode", "start", "power")
                    self.assertEqual(told[0][:3], ("cut", str(2 if how == FAULTS else 1), str(2 - starting)))
                    self.assertEqual(told[1:], [("fault", "1", "0", "42001234")] if how == FAULTS else [])
                    air.reach(m.ONLINE, 40000)
                    self.assertEqual(air.fetch(True), SECURE_PAGE)
                    self.assertEqual(air.told(), [])

    def test_fault_at_letters(self):
        """The address of a fault may be a piece of anything. The log has those of the memory map alone."""
        air = self.home()
        if not air.counts().renews:
            self.skipTest("this compiler cannot renew the library's data")
        self.online(air)
        air.trouble("free", FAULTS)
        air.call("G")
        air.run(2500)
        self.assertEqual([s for s in air.log_lines() if s[0] in ("fault", "place")],
                         [("fault", "1", "0", "42001234"), ("place", "0", "0")])

    def test_death_during_the_stop(self):
        for point in LAST:
            for how in HANGS, FAULTS, SLEEPS:
                with self.subTest(point=point, how=how):
                    air = self.home()
                    if not air.counts().renews:
                        self.skipTest("this compiler cannot renew the library's data")
                    self.online(air)
                    air.trouble(point, how)
                    air.recall()  # in less than the second that the arena has
                    c = air.counts()
                    self.assertEqual((c.runs, c.troubles), (0, 1))
                    self.assertEqual(air.told()[0][2], "3")
                    air.call("c")
                    air.lend()
                    air.reach(m.ONLINE)
                    self.assertEqual(air.fetch(), PAGE)

    def test_errors_at_every_point(self):
        """The library returns an error, once. Nothing hangs, and it goes on by itself."""
        for point in POINTS[1:]:
            with self.subTest(point=point):
                air = self.home()
                if point in ("stop", "deinit") and not air.counts().renews:
                    self.skipTest("this compiler cannot renew the library's data")
                air.trouble(point, FAILS)
                air.hold()
                air.run(60000, lambda f: f.state == m.ONLINE)
                self.assertEqual(air.fetch(), PAGE)
                air.ask(m.WIFI)
                self.off(air)
                self.assertEqual(air.counts().troubles, 1)
                air.ask(m.WIFI, on=True)
                air.reach(m.ONLINE)
                self.assertEqual(air.fetch(), PAGE)

    def test_death_after_death(self):
        air = self.home()
        if not air.counts().renews:
            self.skipTest("this compiler cannot renew the library's data")
        air.trouble("start", HANGS | ALWAYS)
        air.hold()
        air.run(100000)
        starts = air.counts().starts
        self.assertIn(starts, range(3, 7))  # after 2, 4, 8 s and so on
        self.assertEqual(air.facts().reason, m.NOT_STARTED)
        air.trouble("start", 0)
        air.reach(m.ONLINE, 70000)
        self.assertEqual(air.fetch(), PAGE)

    # The log.
    def steps(self, air):
        air.run(1500)
        return [s for s in air.log_lines() if s[0] not in ("heap", "stack", "frames", "flash", "bus")]

    def test_log_of_a_join(self):
        """What it did can be read afterwards, from the start of the driver to the first download."""
        air = self.air(AP("Home", channel=9, rssi=-61))
        air.ask(m.JOIN, "Home", PASS)
        air.reach(m.ONLINE)
        air.fetch(True)
        self.assertEqual([s[:3] for s in self.steps(air)], [
            ("starts", "1"), ("runs", "102"), ("power", "66", "68"), ("join", "0", "1"), ("up", "9", "-61"),
            ("address", "3", "0"), ("clock", "1"), ("server", "3", "0")])
        air.hold()
        air.run(125000)
        lines = air.log_lines()
        heap = [s for s in lines if s[0] == "heap"]
        self.assertEqual(len(heap), 2)  # once a minute
        # The timers have the smallest stack but for the task that only waits. The host's own stacks are elsewhere.
        self.assertEqual({s for s in lines if s[0] == "stack"}, {("stack", "3040", "0", "22")})
        self.assertGreater(int(heap[1][2]), 20000)
        air.dns = False
        self.assertLess(air.fetch(ms=40000)[0], 0)
        self.assertEqual(self.steps(air)[-1][:3], ("server", "2", "-2"))
        air.hold(False)
        air.ask(m.WIFI)
        self.assertEqual([s[0] for s in self.steps(air)], ["stops", "off"])

    def test_log_of_a_refusal(self):
        """Why, the library's reason, how far it came, and what the access point answered."""
        class No(AP):
            def __init__(self, kind, status, **k):
                super().__init__("Home", **k)
                self.kind, self.status = kind, status

            def heard(self, frame):
                if frame[0] == self.kind and frame[4:10] == self.bssid:
                    body = struct.pack("<HHH", 0, 2, self.status) if frame[0] == 0xB0 else struct.pack("<HHH", 0x11, self.status, 0)
                    return [self.mgmt(frame[0] | 0x10, body)]
                return super().heard(frame)

        def last(ap, password=PASS, name="Home"):
            air = self.air(ap)
            air.ask(m.JOIN, name, password)
            air.reach(m.FAILED, 30000)
            steps = self.steps(air)
            i = max(i for i, s in enumerate(steps) if s[0] == "link")
            self.assertEqual([s[0] for s in steps[i:i + 4]], ["link", "answer", "signal", "failed"])
            return steps[i], steps[i + 1], steps[i + 2]

        self.assertEqual(last(No(0xB0, 13, rssi=-70)), (("link", "7", "202", "2"), ("answer", "db0", "0"), ("signal", "6", "-70")))
        self.assertEqual(last(No(0, 17))[:2], (("link", "7", "203", "5"), ("answer", "1110", "0")))
        self.assertEqual(last(AP("Home", silent=True))[0], ("link", "7", "2", "2"))
        self.assertEqual(last(AP("Home"), "wrong password")[0], ("link", "2", "204", "7"))
        self.assertEqual(last(SafeAP("Home", broken=77))[:2], (("link", "7", "202", "2"), ("answer", "4db0", "0")))
        self.assertEqual(last(AP("Home"), PASS, "Gone"), (("link", "1", "201", "0"), ("answer", "0", "0"), ("signal", "0", "0")))

    def test_end_of_the_old_link(self):
        """From one network straight to another, joined or half way: the first one's end is none of the second."""
        for silent in False, True:
            air = self.air(AP("First", silent=silent), AP("Second", number=2, channel=11))
            air.ask(m.JOIN, "First", PASS)
            if silent:
                air.run(1500)
            else:
                air.reach(m.ONLINE)
            self.steps(air)
            air.trouble("leave", LATE)  # the end comes when the second join has been asked for
            air.ask(m.JOIN, "Second", PASS)
            air.reach(m.ONLINE)
            self.assertEqual([s[0] for s in self.steps(air)][:2], ["join", "up"])

    def test_link_that_does_not_end(self):
        """The library never says that the first one is over. After a second it counts as gone."""
        air = self.air(AP("First"), AP("Second", number=2, channel=11))
        air.ask(m.JOIN, "First", PASS)
        air.reach(m.ONLINE)
        air.trouble("leave", UNSAID)
        air.ask(m.JOIN, "Second", PASS)
        air.reach(m.ONLINE, 5000)
        self.assertEqual((air.networks().joined[0], air.told()), (b"Second", []))

    def test_end_of_the_old_search(self):
        """A search that is left for a new one goes on in the library, and its end is not that of the new one."""
        air = self.home(AP("Home"), AP("Other", number=2, channel=11))
        self.online(air)
        air.ask(m.SCAN)
        air.run(300)
        air.ask(m.FORGET, "Home")
        air.ask(m.SCAN)
        air.run(50)
        self.assertTrue(air.networks().searching)
        air.run(10000, lambda f: not air.networks().searching)
        found = air.networks()
        self.assertTrue(found.searched)
        self.assertEqual({n[0] for n in found.near}, {b"Home", b"Other"})

    def test_join_in_a_search(self):
        """The library does one of them at a time. The search ends for the join, which needs one try."""
        for wait in 100, 700, 1400:
            air = self.air(AP("Home"), AP("Other", number=2, channel=11))
            air.ask(m.SCAN)
            air.run(wait)
            air.ask(m.JOIN, "Other", PASS)
            air.reach(m.ONLINE)
            self.assertEqual([s[0] for s in self.steps(air) if s[0] in ("join", "link", "up")], ["join", "up"])

    def test_many_networks(self):
        """More than the ring to CPU0 holds at once, and than the list has room for."""
        air = self.air(*(AP(f"Net{i:02}", number=i, channel=1 + i % 13, rssi=-30 - i) for i in range(60)))
        air.ask(m.SCAN)
        air.run(5000, lambda f: air.networks().searched)
        self.assertEqual([n[0] for n in air.networks().near], [b"Net%02d" % i for i in range(32)])
        self.assertEqual(air.told(), [])

    def test_log_waits(self):
        """Without a reader the newest lines stay, and nothing keeps the device awake in the dark."""
        air = self.home()
        air.call("e", b"\0")
        for _ in range(4):
            self.online(air)
            air.ask(m.WIFI)
            self.off(air)
            air.ask(m.WIFI, on=True)
            air.hold()
        air.ask(m.WIFI)
        self.off(air)
        air.turns()
        air.run(20000)
        self.assertIn(air.turns(), range(9, 12))  # a look every 2 s
        air.call("a", b"\0")
        air.run(100)
        air.turns()
        air.run(20000)
        self.assertEqual((air.turns(), air.lines), (0, []))
        air.call("a", b"\1")
        air.call("e", b"\1")
        air.run(3000 + 45 * 55)
        self.assertEqual(len(air.lines), 41)
        self.assertIn("missed lines", air.lines[0])
        self.assertIn(" bus ", air.lines[-1])
        air.turns()
        air.run(20000)
        self.assertEqual(air.turns(), 0)

    def test_address_repeats(self):
        """DHCP asks again after about 1, 2, 4 and 8 s, for 20 s in all."""
        air = self.air(AP("Home"))
        air.dhcp, asked, serve = False, [], air.dhcp_server
        air.dhcp_server = lambda packet: (asked.append(air.ms), serve(packet))[1]
        air.ask(m.JOIN, "Home", PASS)
        self.assertEqual(air.reach(m.FAILED, 40000).reason, m.NO_ADDRESS)
        gaps = [b - a for a, b in zip(asked, asked[1:])]
        self.assertEqual(len(gaps), 4)
        for gap, about in zip(gaps, (1000, 2000, 4000, 8000)):
            self.assertAlmostEqual(gap, about, delta=about / 4 + 20)
        self.assertAlmostEqual(air.ms - asked[0], 20000, delta=150)
        self.assertEqual(next(s for s in self.steps(air) if s[0] == "address"), ("address", "1", "4", "0"))

    # The rings and the slots.
    def test_full_transmitter(self):
        """The library takes nothing for a while: frames wait or are lost, and no slot is."""
        air = self.home()
        self.online(air)
        for _ in range(3):
            air.turn(JAM, 1)
            air.service.clear()
            air.call("G")
            air.run(4000)
            air.turn(JAM, 0)
            air.run(30000, lambda f: air.service)
            self.assertEqual(air.fetch(True), SECURE_PAGE)
        self.assertEqual(air.told(), [])

    def test_slots_in_turn(self):
        """While the library is full each frame keeps its slot: what goes out later is whole, once and in order."""
        air = self.home()
        self.online(air)
        ap, heard = air.aps[0], []
        air.ethernet = lambda ap, frame: heard.append(frame[34:]) if frame[12:14] == b"\x08\0" and frame[23] == 1 else None

        def ping(number):
            body = struct.pack(">BBHHH", 8, 0, 0, 7, number) + bytes([number]) * 600
            body = body[:2] + struct.pack(">H", m.checksum(body)) + body[4:]
            head = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(body), 1, 0, 64, 1, 0, m.ROUTER, m.CLIENT)
            return head[:10] + struct.pack(">H", m.checksum(head)) + head[12:] + body

        air.turn(JAM, 1)
        for number in range(1, 15):
            air.give(ap, ap.data(t.SNAP + b"\x08\0" + ping(number), m.ROUTER_MAC, True))
            air.run(5)
        air.turn(JAM, 0)
        air.run(200)
        numbers = [struct.unpack(">H", h[6:8])[0] for h in heard]
        self.assertEqual(numbers, sorted(set(numbers)))
        self.assertGreater(len(numbers), 6)  # so many the library holds itself
        for number, h in zip(numbers, heard):
            self.assertEqual((h[0], m.checksum(h), h[8:]), (0, 0, bytes([number]) * 600))

    def test_flood(self):
        """More than the library and the ring can hold is lost, and the keys' frames are not."""
        air = self.home()
        self.online(air)
        ap = air.aps[0]
        air.run(1500)
        for _ in range(5):
            before = air.counts()
            junk = [ap.data(t.SNAP + b"\x08\x00" + bytes(1400), m.ROUTER_MAC, True) for _ in range(30)]
            for frame in junk + [ap.message1()]:
                air.call("R", struct.pack("<bB", ap.rssi, ap.channel) + frame)
            air.sent.clear()
            air.run(200)
            c = air.counts()
            self.assertEqual((c.delivered, c.runs), (c.freed, 1))
            self.assertGreater(c.freed, before.freed)
            self.assertGreaterEqual(len([1 for _, _, d in air.sent if d[0] == 8]), 2)  # both answers
        self.assertEqual(c.most_held, 5)  # of 6: four at CPU0 and one of the keys'
        self.assertEqual(air.fetch(True), SECURE_PAGE)
        self.assertEqual((ap.associations, air.told()), (1, []))


# Those of a radio that the manager sees frame by frame.
for name in "busy_page busy_radio radio_that_only_listens wpa3_changed_password_alone".split():
    setattr(NetworkTest, "test_" + name, None)
del m.ManagerTest


if __name__ == "__main__":
    unittest.main()
