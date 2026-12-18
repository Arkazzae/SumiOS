"""Check the app linker allowlist without a toolchain or an installed ROM ELF."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "apps"))
import rom  # noqa: E402


class AppROM(unittest.TestCase):
    def test_libc(self):
        allowed = """memset memcpy memmove memcmp bzero memccpy memchr strcpy strncpy strcmp
                     strncmp strlen strnlen strstr strcat strncat strchr strrchr strcspn strspn
                     strlcat strlcpy strsep strtok_r abs labs div ldiv qsort"""
        self.assertEqual(set(rom.LIBC), set(allowed.split()))
        self.assertEqual(rom.LIBC["memcpy"], 0x400011f4)
        self.assertEqual(len(set(rom.LIBC.values())), len(rom.LIBC))

    def test_libgcc(self):
        self.assertTrue(all(name.startswith("__") for name in rom.LIBGCC))
        self.assertEqual(rom.LIBGCC["__adddf3"], 0x40002184)
        self.assertEqual(sorted(rom.LIBGCC.values()), list(range(0x4000216c, 0x40002599, 12)))


if __name__ == "__main__":
    unittest.main()
