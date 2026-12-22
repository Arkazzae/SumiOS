#!/bin/sh
# One RAM image for the ROM download path. No serial port is opened. STRIPS_AT
# puts the strips at an address, say 0x3FC8BC00.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
dest=../../build/display_probe
mkdir -p "$dest"
program "$dest/display" ${STRIPS_AT:+-DSTRIPS_AT="$STRIPS_AT"} -I"$board" -DSUMI_PORTABLE_WHITE ../../tests/device/display/probe.c \
    display.c panel.c memory.c "$board/sweep.c" \
    "$gfx/src/stream.c" "$gfx/src/backdrop.c" "$gfx/src/white.c" "$gfx/src/color.c" "$gfx/src/shape.c" \
    "$gfx/src/dim_s3.S" "$gfx/src/transpose_s3.S" "$gfx/src/fill_s3.S"
