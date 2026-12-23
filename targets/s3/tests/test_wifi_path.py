"""The whole path of Wi-Fi as the product would run it, on virtual time.

The access points and servers are test_wifi_manager.py's, and so are most of
the cases. Below the manager is no simulated radio but the code itself:
wifi/system.c, both MAC drivers and the PHY's transmit path, on the register
models of wifi_path.h with made-up transmit data. The chip's own rules are
checked on every access, and the bridge ends with an error if one is broken.
Nothing here opens a network or a device, and nothing is transmitted.
"""
import struct
import unittest

import test_wifi_manager as m

t = m.t
LOSS, DEAF, KEEPS, LINE, LINE_CLEARS, WARM, GUARD, DATA, NO_LOCK = range(9)
USUAL = 0x57
MINUTE = 60_000


class Path(m.Air):
    def ask(self, what, *a, **k):
        ours = super().ask(what, *a, **k)
        if what in (m.JOIN, m.FORGET):
            self.run(5)  # a goodbye takes a moment to leave
        return ours

    def turn(self, knob, value):
        self.take(self.call("y", bytes([knob, value])))

    def counts(self):
        """Since the last call, but for `most` and `most_air`."""
        c = type("Counts", (), {})()
        c.line = b""
        for kind, d in self.call("Y"):
            if kind == "y":
                (c.attempts, c.lost, c.acked, c.missed, c.most, c.most_air, c.dropped, c.warmed,
                 c.writes) = struct.unpack("<9I", d)
            elif kind == "L":
                c.line = d
        return c

    def sleep(self, closed):
        self.take(self.call("s", bytes([closed])))

    def awake(self, on):
        self.take(self.call("a", bytes([on])))


m.Air = Path


class PathTest(m.ManagerTest):

    def home(self, *aps, **k):
        air = self.air(*(aps or (m.AP("Home"),)), stored=m.stored(m.HOME), **k)
        air.counts()
        return air

    def fetch(self, air, ms=20000):
        air.service.clear()
        air.call("G")
        air.run(ms, lambda f: air.service)
        return air.service[0]

    def test_ten_minutes(self):
        """Sixty runs long. Every frame to us is acknowledged, no limit is
        passed, and the temperature is read once a minute."""
        air = self.home()
        self.online(air)
        air.counts()
        for _ in range(10):
            air.run(MINUTE)
            self.assertEqual(self.fetch(air), (200, 6000, 1))
        c = air.counts()
        self.assertEqual((air.powered, air.aps[0].associations, c.missed, c.line), (1, 1, 0, b""))
        self.assertGreater(c.acked, 60)
        self.assertGreater(c.attempts, 60)
        self.assertIn(c.warmed, range(9, 12))
        self.assertLessEqual(c.most, 400)
        self.assertLessEqual(c.most_air, 200000)
        air.hold(False)
        air.run(40000)
        self.assertEqual((air.radio, air.goodbyes), (False, 1))
        self.assertEqual(air.sent[-1][2][0], 0xC0)

    def test_what_ships(self):
        """Without measured data it finds networks and sends nothing."""
        air = self.home()
        air.turn(DATA, 0)
        air.call("I", t.STA)
        air.lend()
        air.ask(m.SCAN)
        self.assertEqual([n for n, _, _ in air.reach(m.OFF).near], [b"Home"])
        air.hold()
        self.assertEqual(air.reach(m.FAILED, MINUTE).reason, m.OUT_OF_REACH)
        air.hold(False)
        air.ask(m.JOIN, "Home", m.PASS)
        self.assertEqual(air.reach(m.FAILED, MINUTE).reason, m.OUT_OF_REACH)
        c = air.counts()
        self.assertEqual((air.sent, c.attempts, c.acked), ([], 0, 0))

    def test_no_evidence_for_the_channel(self):
        air = self.home(m.AP("Home", channel=13))
        air.hold()
        self.assertEqual(air.reach(m.FAILED, MINUTE).reason, m.OUT_OF_REACH)
        self.assertEqual(air.counts().attempts, 0)
        air.aps[0].channel = 11
        air.reach(m.ONLINE, 70000)

    def test_lost_frames(self):
        air = self.home()
        for n in 4, 3, 2:
            air.turn(LOSS, n)
            self.assertEqual(self.fetch(air), (200, 6000, 1))
        self.assertGreater(air.counts().lost, 10)

    def test_without_the_watchdog(self):
        air = self.home()
        air.turn(GUARD, 0)
        air.hold()
        self.assertEqual(air.reach(m.FAILED, MINUTE).reason, m.OUT_OF_REACH)
        self.assertEqual(air.counts().attempts, 0)
        air.turn(GUARD, 1)
        air.reach(m.ONLINE, MINUTE)
        # It stops with a link up: no frame and no acknowledgement from the next turn on.
        air.turn(GUARD, 0)
        air.run(200)
        air.counts()
        air.call("G")
        air.run(5000)
        air.give(air.aps[0], air.aps[0].message1())
        c = air.counts()
        self.assertEqual((c.attempts, c.acked), (0, 0))
        self.assertGreater(c.missed, 0)
        air.turn(GUARD, 1)
        air.run(30000, lambda f: air.service)
        self.assertEqual(self.fetch(air, 90000), (200, 6000, 1))

    def test_temperature(self):
        air = self.home()
        self.online(air)
        air.turn(WARM, USUAL + 90)
        air.run(MINUTE + 1000)
        air.counts()
        self.assertNotEqual(self.fetch(air, 60000)[0], 200)
        air.give(air.aps[0], air.aps[0].message1())
        c = air.counts()
        self.assertEqual((c.attempts, c.acked), (0, 0))
        air.turn(WARM, USUAL + 30)
        air.run(MINUTE + 1000)
        self.assertEqual(self.fetch(air, 90000), (200, 6000, 1))

    def again(self, air):
        """The radio was lost: told, off, and online again by itself."""
        f = air.reach(m.FAILED, 5000)
        self.assertEqual((f.reason, f.link, air.radio), (m.NOT_STARTED, 0, False))
        self.assertIn(b"@wifi why 7 ", air.counts().line)
        at = air.ms
        air.turn(LINE, 0)
        air.reach(m.ONLINE)
        self.assertGreater(air.ms - at, 1900)
        self.assertEqual(self.fetch(air), (200, 6000, 1))

    def test_line_that_stays_up(self):
        air = self.home()
        self.online(air)
        # By hand it goes down: nothing is lost.
        air.turn(LINE_CLEARS, 1)
        air.turn(LINE, 5)
        air.ask(m.SCAN)
        air.run(5000)
        self.assertEqual((air.facts().state, air.powered), (m.ONLINE, 1))
        self.assertEqual(self.fetch(air), (200, 6000, 1))
        # It does not: the power is cut.
        air.turn(LINE_CLEARS, 0)
        air.turn(LINE, 5)
        air.ask(m.SCAN)
        self.again(air)

    def test_hardware_keeps_a_frame(self):
        air = self.home()
        self.online(air)
        air.turn(KEEPS, 1)
        air.call("G")
        self.again(air)

    def test_radio_does_not_start(self):
        air = self.home()
        air.turn(NO_LOCK, 1)
        air.hold()
        self.assertEqual(air.reach(m.FAILED).reason, m.NOT_STARTED)
        air.turn(NO_LOCK, 0)
        air.reach(m.ONLINE)

    def test_dark_and_sleep(self):
        air = self.home()
        self.online(air)
        air.awake(False)  # a service still needs it
        self.assertEqual(self.fetch(air), (200, 6000, 1))
        self.assertTrue(air.radio)
        air.hold(False)
        air.run(200)
        self.assertEqual((air.radio, air.goodbyes), (False, 1))
        air.awake(True)
        air.hold()
        air.reach(m.ONLINE)
        air.sleep(True)
        self.assertEqual((air.radio, air.goodbyes), (False, 2))
        writes = air.counts().writes
        air.run(10000)
        c = air.counts()
        self.assertEqual((c.attempts, c.writes), (0, writes))
        air.sleep(False)
        air.reach(m.ONLINE)
        # Off by the switch, in the middle of a fetch.
        air.call("G")
        air.run(20)
        air.ask(m.WIFI)
        self.assertFalse(air.radio)
        air.counts()
        air.run(70000)
        self.assertEqual(air.counts().attempts, 0)


# Those that turn a knob of the simulated radio, or look at the manager alone,
# stay with test_wifi_manager.py.
KEPT = """service_from_saved_network password_leaves_memory clock_follows_link clock_kept_over_a_restart
daily_attempt_waits_an_hour manual_clock_is_left_alone deaf_time_server search search_while_online
joined strongest_known hidden_known_network join join_hidden wrong_password_or_absent wpa3
wpa3_wrong_password wpa3_twins changed_password_falls_back no_address silent_access_point
access_point_returns changes_channel moves_to_the_strongest_after_loss thrown_out_at_once
lost_lease_ends_connection garbage stop_joining forget switch recall_in_every_phase
cable_is_never_used toolkit_search""".split()
for name in dir(m.ManagerTest):
    if name.startswith("test_") and name[5:] not in KEPT:
        setattr(PathTest, name, None)
assert all(hasattr(m.ManagerTest, "test_" + name) for name in KEPT)
del m.ManagerTest


if __name__ == "__main__":
    unittest.main()
