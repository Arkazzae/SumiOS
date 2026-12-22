#!/bin/sh
# Two RAM images for the ROM download path and their layout check: clock leaves
# the band gap alone, trim sets it as the system does. No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/clock
dest=../../build/clock_probe
mkdir -p "$dest"
program "$dest/clock" -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP "$src/probe.c" boot/loader/sha256.c memory.c
program "$dest/trim" -DS3_CLOCK_SWITCH "$src/probe.c" boot/loader/sha256.c memory.c
for image in clock trim; do
    "$python" -B "$src/layout.py" "$dest/$image.elf"
done
