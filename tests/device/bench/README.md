# S3 drawing comparisons

Run `make test-s3` for the native comparison in QEMU. The [build](build.sh)
uses the SumiOS loader and maps the graphics and UI code and assets
directly from the disposable flash image. It checks dimming, transpose
and white-layer composition against their C counterparts. The runner
requires all 36 cases and checks the stack guard. Times from QEMU cannot
be compared with the board.

The [S3 manual, section 1.8.37](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=113)
defines EE.LDXQ.32 with a word index relative to the given base. In the
[pinned QEMU source](https://github.com/espressif/qemu/blob/esp-develop-9.2.2-20260417/target/xtensa/translate_tie_esp32s3.c#L4237-L4242)
the helper subtracts one word. A test with two distinct adjacent words
prints the actual offset before drawing. Only this test build enables
`SUMI_TEST_LDXQ`. It compensates for -4 in the lookup table base, accepts
zero unchanged and fails for an unknown result. The ordinary driver and
the hardware comparison use the original instructions.

The existing [device runner](run.py) measures a release build on a physical
board at 240 MHz. It still uses ESP-IDF and writes slot B and OTA metadata.
The two adapters share the drawing cases and comparison code.
