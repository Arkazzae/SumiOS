#!/usr/bin/env python3
"""What an app asks for in the word `memory`, read by sdk/large.h for the systems and the stage and
by tools/apps/build.py for the packages. Needs a C compiler."""

import importlib.util
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KIB = 1024
READER = r"""
#include <stdio.h>
#include <stdlib.h>
#include "large.h"
/* The word of each argument, and what OS_LARGE makes of the limits. */
_Static_assert(OS_LARGE(OS_STATE_MAX, OS_BLOCK_MAX) == (200u << 16 | 8192), "limits");
_Static_assert(OS_LARGE(3, 1) == (1u << 16 | 3) && OS_LARGE(3, 1024) == OS_LARGE(3, 1) &&
               OS_LARGE(3, 1025) == (2u << 16 | 3), "rounding");
_Static_assert(OS_LARGE(65536 + 3, 1) == (1u << 16 | 65535), "a state that would run into the block");
int main(int n, char **words)
{
    for (int i = 1; i < n; ++i) {
        os_asks_t asks;
        if (os_asks((uint32_t)strtoul(words[i], NULL, 0), &asks))
            printf("%u %u\n", (unsigned)asks.state, (unsigned)asks.block);
        else
            puts("no");
    }
}
"""


def large(state, kib):
    return kib << 16 | state


# The word, then the state and the block, or None when the app is refused.
WORDS = {
    0: (0, 0),
    1: (1, 0),
    3212: (3212, 0),
    48 * KIB: (48 * KIB, 0),
    48 * KIB + 1: None,
    0xFFFF: None,
    # A structure that is too large, not a small state beside a small block.
    64 * KIB: None,
    70000: None,
    2048 * KIB - 1: None,
    large(8 * KIB, 31): None,
    large(0, 32): (0, 32 * KIB),
    large(3212, 160): (3212, 160 * KIB),
    large(8 * KIB, 200): (8 * KIB, 200 * KIB),
    large(8 * KIB + 1, 200): None,
    large(8 * KIB, 201): None,
    large(0xFFFF, 1): None,
    0xFFFFFFFF: None,
}
# The bits that no limit reaches mean nothing yet. An app that sets one is refused, so that a later
# system can give them a meaning.
SPARE = (14, 15, *range(24, 32))
WORDS.update({large(3212, 160) | 1 << bit: None for bit in SPARE})
WORDS.update({3212 | 1 << bit: None for bit in SPARE if bit > 15})


class Memory(unittest.TestCase):
    def test_the_device_reads_the_word(self):
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / "reader.c", Path(folder) / "reader"
            source.write_text(READER)
            subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Werror",
                            f"-I{ROOT / 'sdk'}", f"-I{ROOT / 'sdk' / 'include'}",
                            f"-I{ROOT / 'components' / 'gfx' / 'include'}", "-o", program, source],
                           check=True)
            out = subprocess.run([program, *map(str, WORDS)], check=True, capture_output=True,
                                 text=True).stdout.splitlines()
        self.assertEqual(out, ["no" if w is None else f"{w[0]} {w[1]}" for w in WORDS.values()])

    def test_the_build_reads_the_same(self):
        spec = importlib.util.spec_from_file_location("build", ROOT / "tools" / "apps" / "build.py")
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        for word, want in WORDS.items():
            if want is None:
                with self.assertRaises(build.Refused, msg=hex(word)):
                    build.asks(word)
            else:
                self.assertEqual(build.asks(word), want, hex(word))
        for word, sentence in ((48 * KIB + 1, "OS_LARGE"), (70000, "70000 bytes of memory"),
                               (large(9000, 40), "state of 9000 bytes"),
                               (large(9, 201), "block of 205824 bytes")):
            with self.assertRaisesRegex(build.Refused, sentence):
                build.asks(word)


if __name__ == "__main__":
    unittest.main()
