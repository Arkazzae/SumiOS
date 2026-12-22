"""The check for calls into the ROM's radio code, on made-up sources and images."""
import struct
import unittest

import rom_radio
import test_ramcheck

READ, WRITE, KNOWN = 0x40005D54, 0x40005D6C, 0x40000A20


class Check(unittest.TestCase):
    def test_sources(self):
        for text in ("PROVIDE(r = 0x40005d54);", "f = (call_t)0x40005D6Cu;", "x\n  0x4004d9d4,", "0x40002a78", "0x4000642C"):
            self.assertEqual(len(rom_radio.in_text(text)), 1, text)
        self.assertEqual(rom_radio.in_text("a\nb 0x40005d54")[0][0], 2)
        self.assertIn("radio", rom_radio.in_text("0x40005d54")[0][1])
        self.assertIn("unknown", rom_radio.in_text("0x40005d58")[0][1])
        for text in ("PROVIDE(rom_read = 0x40000a20);", "0x40000000", "0x60008800", "0x40380000", "0x140005d54"):
            self.assertEqual(rom_radio.in_text(text), [], text)

    def test_images(self):
        image = test_ramcheck.image
        self.assertEqual(rom_radio.in_image(image((KNOWN, 0, 0x40004136))), [])  # "entry", not a call
        for address in (READ, WRITE, rom_radio.RADIO[0], rom_radio.RADIO[-1]):
            found = rom_radio.in_image(image((KNOWN, address)))
            # The words are in the code in RAM and in the code in flash.
            self.assertEqual([at for at, _ in found], [test_ramcheck.TEXT + 4, test_ramcheck.IROM + 4])
        # The same word in data is no call.
        data = bytearray(image((READ,)))
        flags = struct.pack("<I", 2)
        for section in (test_ramcheck.TEXT, test_ramcheck.IROM):
            at = data.index(struct.pack("<3I", 1, 6, section))
            data[at + 4:at + 8] = flags
        self.assertEqual(rom_radio.in_image(bytes(data)), [])

    def test_tree(self):
        self.assertEqual(rom_radio.main([]), 0)


if __name__ == "__main__":
    unittest.main()
