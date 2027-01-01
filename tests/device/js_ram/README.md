# The JavaScript parser's loops in assembly

[js_scan.c](../../../apps/browser/js_scan.c) has four loops in assembly, each with a twin in C. This probe checks that both give the same, and counts what they take for the samples in `tests/data/js`.

```sh
sh tests/device/js_ram/build.sh --qemu    # builds and runs it in the emulator
sh tests/device/js_ram/build.sh           # an image for the RAM of the chip
python3 -BS tests/device/js_ram/run.py    # checks that image only
```

Put the [native toolchain](../../../targets/s3/README.md) on `PATH`. `QEMU` names the emulator when `qemu-system-xtensa` is not on `PATH` too.

It first compares every value of a byte at every place of a 16-byte block, random bytes and random signs, from every start, with too little room for brackets too. Any difference prints a line with `!`. Then come the three samples with these lines:

| Line | Numbers |
| --- | --- |
| `index`, `find`, `brackets` | bytes, count in assembly, count in C |
| `name` | bytes, both counts, names |
| `script` | bytes, count, nodes |
| `functions` | bytes, count with every function parsed too, functions |
| `wrong` | differences, which has to be 0 |

In the emulator the counts are **instructions**. It has no model of the pipeline or the caches. On the chip they are **cycles at 40 MHz from internal RAM**, the least of five runs. An app runs from flash, so there the first pass over code and data takes longer.

To measure on a board, connect a Cardputer ADV and give its port. Nothing is written to flash, and the board restarts at the end.

```sh
python3 tests/device/js_ram/run.py PORT --expect-native
```

**Nobody has run this on a board yet.** In the emulator, on 2027-01-01, `wrong` was 0 and the sample `page.js` with 2,601 bytes took:

| | Assembly | C |
| --- | ---: | ---: |
| `index` | 4,550 | 31,837 |
| `find` | 1,651 | 23,338 |
| `brackets` | 7,652 | 12,961 |
| `name` | 17,106 | 17,119 |
