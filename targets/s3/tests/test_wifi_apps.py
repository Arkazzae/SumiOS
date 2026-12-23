"""What an app meets while Wi-Fi comes and goes, on virtual time.

The requests are Toolkit's, through os_request and the same job layer, room and
wait for the network as those of News, Mail, Nami, FTP, GitHub, Docker and SSH.
The access points and servers are test_wifi_manager.py's. Nothing here opens a
network or device.
"""
import unittest

import test_wifi_manager as m

CLOCKLESS = {"utc": 0, "before": ()}


class AppsTest(unittest.TestCase):
    air = m.ManagerTest.air

    def ask(self, air):
        self.assertEqual(air.request("info"), m.PENDING)
        start = air.ms
        result, _ = air.answer()
        return result, air.ms - start

    def test_first_request_turns_the_radio_on(self):
        """A cold radio looks, joins and gets an address within one request."""
        air = self.air(m.AP("Home"), stored=m.stored(m.HOME))
        air.run(500)
        self.assertEqual((air.powered, air.facts().state), (0, m.OFF))
        result, took = self.ask(air)
        self.assertGreater(result, 0)
        self.assertGreater(took, 1100)  # it needed more than the old second
        self.assertEqual(air.powered, 1)
        # Nobody needs it: off after the linger, and on again for the next one.
        air.reach(m.OFF, 40000)
        self.assertGreater(self.ask(air)[0], 0)
        self.assertEqual(air.powered, 2)

    def test_network_comes_and_goes(self):
        home = m.AP("Home")
        air = self.air(stored=m.stored(m.HOME))
        for _ in range(2):
            air.aps = []
            result, took = self.ask(air)
            self.assertEqual(result, m.OFFLINE)
            self.assertLess(took, 21000)
            air.aps = [home]
            home.reset()
            self.assertGreater(self.ask(air)[0], 0)
            # It goes while nobody asks. The manager notices after ten seconds.
            air.aps = []
            air.run(12000)
            self.assertFalse(air.facts().online)

    def test_no_known_network(self):
        air = self.air(m.AP("Other"))
        result, took = self.ask(air)
        self.assertEqual(result, m.OFFLINE)
        self.assertLess(took, 5000)

    def test_switched_off(self):
        """The answer comes at once, and an app that waits hears it too."""
        air = self.air(m.AP("Home"), stored=m.stored(m.HOME))
        air.ask(m.WIFI, on=False)
        result, took = self.ask(air)
        self.assertEqual(result, m.OFFLINE)
        self.assertLess(took, 200)
        self.assertEqual(air.powered, 0)
        air.ask(m.WIFI, on=True)
        air.aps = []
        self.assertEqual(air.request("info"), m.PENDING)
        air.run(500)
        air.ask(m.WIFI, on=False)
        self.assertEqual(air.answer(1000)[0], m.OFFLINE)

    def test_clock_by_itself(self):
        """The time comes with the first join, without a question, and stays."""
        air = self.air(m.AP("Home"), stored=m.stored(m.HOME), **CLOCKLESS)
        air.run(20000, lambda f: f.synced)
        self.assertEqual(air.times, 1)
        self.assertAlmostEqual(air.facts().synced, m.NOW + air.ms // 1000, delta=1)
        synced = air.facts().synced
        air.reach(m.OFF, 45000)
        for on in False, True:
            air.ask(m.WIFI, on=on)
            air.run(1000)
            f = air.facts()
            self.assertEqual((f.synced, f.online), (synced, 0))
        self.assertGreater(self.ask(air)[0], 0)
        self.assertEqual(air.facts().synced, synced)  # known for a day


if __name__ == "__main__":
    unittest.main()
