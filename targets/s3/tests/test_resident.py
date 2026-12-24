"""The linker's statement and the check of the list (boot/resident.py), on a
made-up list and link map: no compiler."""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / "boot"))
import resident

LIST = """# What stays.
flash.c: erase
idle.S: .idle_vectors s3_idle
show.c: s3_show
@sram0
# Sound and hot code.
i2s.c: take
path.c: fill
libgcc:_bswapsi2.o
"""


def linked(*sections):
    return "".join(f" {section:<14} 0x{at:016x} 0x20 {obj}\n" for section, at, obj in sections)


GOOD = [(".text.erase", 0x40380100, "build/1-flash.c.o"), (".idle_vectors", 0x40381C00, "build/2-idle.S.o"),
        (".text.s3_idle", 0x40380200, "build/2-idle.S.o"), (".text.s3_show", 0x40380300, "build/3-show.c.o"),
        (".text.take", 0x40374000, "build/4-i2s.c.o"), (".text.fill", 0x40374100, "build/5-path.c.o"),
        (".text", 0x40374200, "lib/libgcc.a(_bswapsi2.o)")]


class Resident(unittest.TestCase):
    def test_marker(self):
        window, far = resident.split(LIST)
        self.assertEqual(window, [("flash.c", "erase"), ("idle.S", ".idle_vectors"), ("idle.S", "s3_idle"),
                                  ("show.c", "s3_show")])
        self.assertEqual(far, [("i2s.c", "take"), ("path.c", "fill"), ("libgcc:_bswapsi2.o", None)])
        self.assertEqual(list(resident.entries(LIST)), window + far)
        self.assertEqual(resident.split("a.c: f\n"), ([("a.c", "f")], []))
        with self.assertRaisesRegex(ValueError, "twice"):
            resident.split("@sram0\n@sram0\n")

    def test_the_list_of_the_tree(self):
        window, far = resident.split((HERE / "boot/resident.list").read_text())
        # The start, the copy and the way to a restart stand before the marker.
        for entry in (("start.S", "boot"), ("ram_start.c", "s3_ram_start"), ("ram_start.c", "s3_sram0_load"),
                      ("ram_start.c", "start_failed"), ("idle.S", ".idle_vectors"), ("guard.c", "s3_fault_stop")):
            self.assertIn(entry, window)
            self.assertNotIn(entry, far)

    def test_two_sections(self):
        text = resident.statement(*resident.split(LIST))
        first, second = text.split(".sram0 : {")
        self.assertIn(".text.s3_show", first)
        self.assertIn(">iram", first)
        for name in (".text.take", ".literal.take", ".text.fill", "libgcc.a:_bswapsi2.o"):
            self.assertIn(name, second)
            self.assertNotIn(name, first)
        self.assertIn(">sram0", second)
        # The vectors come last in the window.
        self.assertGreater(first.index(".idle_vectors)"), first.index(".text.s3_show"))

    def test_one_section(self):
        """An image without a plan has the window alone, the marker ignored."""
        text = resident.statement(list(resident.entries(LIST)))
        self.assertNotIn("sram0", text)
        self.assertIn(".text.take", text)

    def test_map(self):
        window, far = resident.split(LIST)

        def wrong(sections):
            text = linked(*sections)
            return (resident.missing(window, text, resident.WINDOW) +
                    resident.missing(far, text, resident.SRAM0))

        self.assertEqual(wrong(GOOD), [])
        for i, (section, at, obj) in enumerate(GOOD):
            moved = 0x40374800 if at >= 0x40380000 else 0x42100800
            with self.subTest(section=section):
                self.assertEqual(len(wrong(GOOD[:i] + [(section, moved, obj)] + GOOD[i + 1:])), 1)
                self.assertIn("not in the image", wrong(GOOD[:i] + GOOD[i + 1:])[0])
                # What the linker discarded has no place to be wrong.
                self.assertEqual(wrong(GOOD[:i] + [(section, 0, obj)] + GOOD[i + 1:]), [])

    def test_library(self):
        """The closed libraries mark their code for RAM themselves, so the list names no function."""
        window, _ = resident.split((HERE / "vendor/ram.list").read_text())
        self.assertIn(("lib*.a", ".iram1"), window)
        text = resident.statement([("lib*.a", ".iram1"), ("lib*.a", ".iram1.*")])
        self.assertRegex(text, r"\*/lib\*\.a:\(.* \.iram1 \.iram1\.\*\)")
        for obj, at, faults in (("espressif/lib/libpp.a(pp.o)", 0x40380400, 0), ("espressif/lib/libpp.a(pp.o)", 0x42100000, 1),
                                ("build/libpp.o", 0x40380400, 1)):
            wrong = resident.missing([("lib*.a", ".iram1.*")], linked((".iram1.3", at, obj)), resident.WINDOW)
            self.assertEqual(len(wrong), faults, (obj, wrong))


if __name__ == "__main__":
    unittest.main()
