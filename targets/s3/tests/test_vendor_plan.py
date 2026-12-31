"""The RAM plans of an image with the closed driver, without Bluetooth and with it."""
import json
from pathlib import Path
import sys
import unittest
from unittest import mock

VENDOR = Path(__file__).resolve().parents[1] / "vendor"
sys.path[:0] = [str(VENDOR), str(VENDOR.parents[2] / "tools/ram")]
import plan
import ram_plan

# From ESP-IDF's bootloader linker script: the ROM starts CPU1 with a stack in here.
ROM_STACK = 0x3FCEB710, 0x3FCED710


class Plan(unittest.TestCase):
    bluetooth = False

    @classmethod
    def setUpClass(cls):
        cls.model = ram_plan.load(cls.bluetooth)
        cls.when = {b["name"]: set(b["when"]) for b in ram_plan.merged(cls.bluetooth)["buffers.json"]["buffers"]}
        cls.radios = {"ble", "wifi"} if cls.bluetooth else {"wifi"}
        cls.placed = plan.place(cls.model)
        cls.ours = plan.load(ram_plan.RAM)

    def test_fits(self):
        self.assertEqual(plan.check(self.model, self.placed), [])

    def test_modes(self):
        """Every mode of the system. The switch of the one radio may stay on beside
        the other, so both hosts have their memory; the PHY's owner has the rest."""
        modes = {frozenset(m) for m in self.model.modes}
        self.assertEqual(modes, {frozenset(m) for m in self.ours.modes if self.bluetooth or not {"ble", "wifi"} <= set(m)})
        self.assertTrue(any(self.radios | {"portal", "app", "job-1"} <= m for m in modes))
        for name in ("wifi", "vendor-static", "vendor-stack"):
            self.assertEqual(self.when[name], self.radios, name)

    def test_stack_of_the_rom(self):
        """Beside a closed driver only what CPU1 itself fills after its start lies there."""
        start, size = self.placed["vendor-static"]
        self.assertLessEqual(start, ROM_STACK[0])
        self.assertGreaterEqual(start + size, ROM_STACK[1])
        for name, (at, size) in self.placed.items():
            if name != "vendor-static" and at < ROM_STACK[1] and ROM_STACK[0] < at + size:
                self.assertFalse((self.radios | {"always"}) & self.when[name], name)
                alone = [m for m in self.model.modes if self.when[name] & set(m) and self.radios & set(m)]
                self.assertEqual(alone, [], name)

    def test_in_one_piece(self):
        """As in the system's plan: code, data and stack without a gap."""
        placed = self.placed
        self.assertEqual(placed["small-state"][0], sum(placed["resident-code"]))
        self.assertEqual(sum(placed["small-state"]), placed["stack"][0])
        self.assertEqual(sum(placed["arena"]), placed["pixels"][0])

    def test_pictures_from_cpu1(self):
        """send.c: 17 blocks of eight rows, in two pieces, as wide as both together
        allow. None of it is the arena's."""
        pieces = [self.placed[name] for name in ("send-high", "send-low")]
        columns = sum(size for _, size in pieces) // 272 // 16 * 16
        self.assertGreaterEqual(columns, 80)
        self.assertGreaterEqual(sum(size // (columns * 16) for _, size in pieces), 17)
        start, size = self.placed["arena"]
        for name in ("send-high", "send-low", "core1"):
            self.assertTrue(sum(self.placed[name]) <= start or self.placed[name][0] >= start + size, name)
        # What the two say to each other, and CPU1's stack, may not lie where the
        # ROM starts CPU1: it is written before that.
        at, size = self.placed["core1"]
        self.assertTrue(at >= ROM_STACK[1] or at + size <= ROM_STACK[0])
        self.assertEqual(at % 64, 0)
        for name in ("send-high", "send-low", "core1"):
            self.assertEqual(self.when[name], {"game"})


class Bluetooth(Plan):
    bluetooth = True


class Names(unittest.TestCase):
    def test_must_exist(self):
        text = (VENDOR / "ram_plan.json").read_text()
        for old, new in (('"home-shell"', '"home-shall"'), ('{"size": 2784}', '{"bytes": 2784}')):
            self.assertIn(old, text)
            new_text, real = text.replace(old, new), Path.read_text
            with mock.patch.object(Path, "read_text", autospec=True,
                                   side_effect=lambda p: new_text if p.parent == VENDOR else real(p)):
                with self.assertRaisesRegex(ValueError, "home-sh"):
                    ram_plan.merged()


if __name__ == "__main__":
    unittest.main()
