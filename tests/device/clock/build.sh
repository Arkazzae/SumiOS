#!/bin/sh
# One RAM image for the ROM download path and its layout check. No serial
# port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/clock
dest=../../build/clock_probe
mkdir -p "$dest"
program "$dest/clock" -DS3_CLOCK_SWITCH "$src/probe.c" boot/loader/sha256.c memory.c
"$python" -B "$src/layout.py" "$dest/clock.elf"
