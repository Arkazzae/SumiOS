#!/bin/sh
# RAM images for the ROM download path and their layout checks. trim writes the
# band-gap trim as the system does, clock and parts only take the one they find.
# No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/clock
dest=../../build/clock_probe
mkdir -p "$dest"
program "$dest/clock" -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP "$src/probe.c" boot/loader/sha256.c memory.c
program "$dest/trim" -DS3_CLOCK_SWITCH "$src/probe.c" boot/loader/sha256.c memory.c
program "$dest/parts" -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP -I"$board" "$src/parts.c" boot/loader/sha256.c memory.c bus.c keys.c \
    vault_random.c battery.c radio/phy/analog.c card/sd.c card/spi.c -T boot/rom.ld
for image in clock trim parts; do
    "$python" -B "$src/layout.py" "$dest/$image.elf"
done
