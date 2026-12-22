#!/bin/sh
# RAM images for the ROM download path and their layout checks: clock leaves the
# band gap alone, trim sets it as the system does, parts reads the bus, the card
# and the flash at both speeds. No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/clock
dest=../../build/clock_probe
mkdir -p "$dest"
program "$dest/clock" -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP "$src/probe.c" boot/loader/sha256.c memory.c
program "$dest/trim" -DS3_CLOCK_SWITCH "$src/probe.c" boot/loader/sha256.c memory.c
program "$dest/parts" -DS3_CLOCK_SWITCH -I"$board" "$src/parts.c" boot/loader/sha256.c memory.c bus.c keys.c \
    vault_random.c battery.c card/blocks.c card/sd.c card/spi.c -T boot/rom.ld
"$python" -B "$src/parts.py" --image "$dest/parts.elf"
for image in clock trim; do
    "$python" -B "$src/layout.py" "$dest/$image.elf"
done
