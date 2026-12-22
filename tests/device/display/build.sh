#!/bin/sh
# Two RAM images for the ROM download path, at 40 MHz and, fast, after the
# system's clock start. No serial port is opened. STRIPS_AT puts the strips of
# both at an address, say 0x3FC8BC00.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
dest=../../build/display_probe
mkdir -p "$dest"
probe() {
    name=$1
    shift
    program "$dest/$name" "$@" ${STRIPS_AT:+-DSTRIPS_AT="$STRIPS_AT"} -I"$board" -DSUMI_PORTABLE_WHITE ../../tests/device/display/probe.c \
        display.c panel.c memory.c "$board/sweep.c" \
        "$gfx/src/stream.c" "$gfx/src/backdrop.c" "$gfx/src/white.c" "$gfx/src/color.c" "$gfx/src/shape.c" \
        "$gfx/src/dim_s3.S" "$gfx/src/transpose_s3.S" "$gfx/src/fill_s3.S"
}
probe display
probe fast -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP clock.c
"$python" -B ../../tests/device/clock/layout.py "$dest/fast.elf"
