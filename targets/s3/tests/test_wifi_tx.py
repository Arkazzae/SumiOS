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


class Untouched(unittest.TestCase):
    """The driver as wifi_tx_driver() fills it in. The other tests put a
    key recorder and the access point's clock in its place."""

    def test_association_and_data(self):
        for pattern in (b"", bytes([LOST, ACKED]), bytes([COLLISION, ACK_LOST, LATE, ACKED])):
            with self.subTest(pattern=pattern):
                bridge = base.Bridge()
                bridge.call("I", base.STA + bytes([0, 0, 1]))
                ap = base.AccessPoint(bridge)
                bridge.call("W", pattern)
                bridge.connect(base.SSID, base.PASS)
                ap.associate()
                out = ap.handshake()
                self.assertIsNotNone(out)
                self.assertEqual(base.events(out), [(base.CONNECTED, 0)])
                self.assertEqual([d for k, d in out if k == "K"], [])
                body = bytes(range(40))
                frame = ap.data_frame(b"\x08\x00" + body, ap.tk)
                self.assertEqual(bridge.receive(frame),
                                 [("P", base.ether(base.STA, base.PEER, 0x0800, body))])
                self.assertEqual(bridge.receive(frame), [])     # a replay
                out = bridge.call("E", base.ether(base.PEER, base.STA, 0x0800, body))
                self.assertEqual(out[-1], ("B", b"\1"))
                pn, _, plain = base.ccmp_decrypt(ap.tk, base.frames(out)[0])
                self.assertEqual((pn, plain), (1, base.SNAP + b"\x08\x00" + body))
                bridge.close()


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
