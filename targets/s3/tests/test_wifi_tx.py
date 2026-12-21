"""The WPA2 station through the transmit driver and a model of the MAC,
against the access point of test_wifi.py.

Every handshake test of test_wifi.py runs again, on a clean medium and
on several bad ones. The bridge also fails if the driver broke a rule
of the model. Nothing here opens a network or device.
"""
import struct
import unittest

import test_wifi as base

ACKED, LOST, ACK_LOST, COLLISION, BUSY, SILENT, _, LATE, INSTANT, ERROR = range(10)


class Air(base.Handshake):
    """The tests of Handshake with a repeating pattern of outcomes."""
    pattern = b""

    def setUp(self):
        super().setUp()
        self.bridge.call("W", self.pattern)

    # The driver holds no hardware keys.
    test_key_offload = None

    def counters(self):
        names = "attempts sent failed busy expired acks unanswered".split()
        return dict(zip(names, struct.unpack("<7I", self.bridge.call("N")[0][1])))


class Clean(Air):
    def test_counters(self):
        self.bridge.connect(base.SSID, base.PASS)
        self.ap.associate()
        self.assertIsNotNone(self.ap.handshake())
        n = self.counters()
        # Authentication, association, messages 2 and 4.
        self.assertEqual((n["attempts"], n["sent"]), (4, 4))
        self.assertEqual((n["failed"], n["busy"], n["expired"]), (0, 0, 0))
        # The access point's unicast frames were all acknowledged:
        # authentication, association, messages 1 and 3.
        self.assertEqual((n["acks"], n["unanswered"]), (4, 0))


class Lossy(Air):
    pattern = bytes([LOST, ACKED])

    def test_counters(self):
        self.bridge.connect(base.SSID, base.PASS)
        self.ap.associate()
        self.assertIsNotNone(self.ap.handshake())
        n = self.counters()
        self.assertEqual((n["attempts"], n["sent"], n["failed"]), (8, 4, 0))


class AckLost(Air):
    pattern = bytes([ACK_LOST, ACK_LOST, ACKED])


class Contention(Air):
    pattern = bytes([COLLISION, BUSY, ACKED])


class Late(Air):
    pattern = bytes([LATE, INSTANT, SILENT, ACKED])


class Dead(unittest.TestCase):
    """Nobody answers: the station gives up, the driver stays usable."""

    def test_no_access_point(self):
        bridge = base.Bridge()
        ap = base.AccessPoint(bridge)
        bridge.connect(base.SSID, base.PASS)
        bridge.call("W", bytes([LOST]))
        for _ in range(100):
            if bridge.channel == base.CHANNEL:
                bridge.receive(base.beacon())
            self.assertEqual(base.frames(bridge.tick(130)), [])
        bridge.call("W")
        ap.associate()
        self.assertIsNotNone(ap.handshake())
        bridge.close()


if __name__ == "__main__":
    unittest.main()
