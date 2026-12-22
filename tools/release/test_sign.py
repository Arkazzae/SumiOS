"""Verify a list that the daily key signed using the device's keys, independent of expiry."""

import unittest
from pathlib import Path

import sign

LIST = Path(__file__).resolve().parents[2] / "tests/data/signed_list.json"


def accepted(data, signature, keys):
    # sign.verify receives the selected point and just reads r and s. Check the
    # device envelope first, including its exact length and public-key slot.
    if len(signature) != 66 or signature[0] != sign.FORMAT:
        return False
    slot = signature[1]
    if slot >= len(keys) or keys[slot] is None:
        return False
    return sign.verify(keys[slot], data, signature)


class PublicUpdate(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.keys = sign.source_keys()
        cls.data = LIST.read_bytes()
        cls.signature = LIST.with_name(LIST.name + ".sig").read_bytes()

    def test_exact_bytes(self):
        self.assertTrue(accepted(self.data, self.signature, self.keys))

    def test_changed_or_truncated_list(self):
        changed = bytearray(self.data)
        changed[len(changed) // 2] ^= 1
        for data in (bytes(changed), self.data[:-1]):
            self.assertFalse(accepted(data, self.signature, self.keys))

    def test_changed_signature(self):
        for offset in (2, 34, 65):
            with self.subTest(offset=offset):
                signature = bytearray(self.signature)
                signature[offset] ^= 1
                self.assertFalse(accepted(self.data, bytes(signature), self.keys))

    def test_invalid_envelope(self):
        sig = self.signature
        for invalid in (b"", sig[:1], sig[:-1], sig + b"\0",
                        bytes([sig[0] ^ 1]) + sig[1:], sig[:1] + b"\xff" + sig[2:]):
            self.assertFalse(accepted(self.data, invalid, self.keys))


if __name__ == "__main__":
    unittest.main()
