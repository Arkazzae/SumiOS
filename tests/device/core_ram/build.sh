#!/bin/sh
# No port access. The optional second image uses UART0 in the emulator.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
core=../../tests/device/core_ram/main
player=../../components/player
bin=../../build/core_ram
mkdir -p "$bin"
set -- "${1:-}" -O2 -I. -I"$gfx/src" -I"$player/include" -I"$player/src" \
    "$core/main.c" "$core/original.c" "$gfx/src/surface.c" "$gfx/src/fill_s3.S" \
    "$player/src/resample.c" memory.c format.c decimal.c
mode=$1
shift
program "$bin/core_ram" "$@"
if [ "$mode" = --qemu ]; then
    program "$bin/primary" --cold "$@"
    cp "$out/rescue/rescue.bin" "$bin/rescue.bin"
    sh boot/loader/build.sh "$bin/primary.bin" "$bin/rescue.bin" "$bin"
fi
